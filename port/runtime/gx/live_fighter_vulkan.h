// Vulkan drawing of the Redesigned UI's live GPU fighters (live_fighter.h), the same look and
// behaviour as the Direct3D 12 renderer (live_fighter_d3d12.h): each slot draws its fighter into a
// 4x MSAA RGBA8 + D32 target with dynamic rendering (the mesh pulled from storage buffers by vertex
// index, skinned by the frame's palette, lit by the CPU rasterizer's cel_lite_broadcast look), then a
// resolve pass averages the samples, darkens the contact creases, draws G&W's edge and writes
// straight alpha into the slot's texture, which the overlay samples through
// ImGui_ImplVulkan_AddTexture (the caller's). Shaders: live_fighter_shaders.h, compiled to SPIR-V by
// the caller's compiler (DXC); the picture is upright through a negative viewport height.
//
// Off the render thread: shader modules, layouts, pipelines and the upload ring are made on a thread
// of their own (start_init); a fighter's buffers (a staging copy and the device-local buffer) and its
// descriptor set are made on the asset worker (prepare), so the render thread only records one buffer
// copy on its first draw; a slot's targets are made on a thread when the overlay first asks for a
// size (request), and the still portrait shows meanwhile. Nothing a frame in flight may still use is
// destroyed before that frame is done (retire, in_use).
//
// The renderer loads the device functions it uses itself (vkGetDeviceProcAddr), so it works from
// the game's backend and from the tests alike.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "live_fighter.h"
#include "live_fighter_shaders.h"

namespace gx::live_fighter {

#define MU_LF_VK_FUNCS(X)                                                                                     \
  X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory)   \
  X(vkBindBufferMemory) X(vkMapMemory) X(vkUnmapMemory) X(vkCreateImage) X(vkDestroyImage)                    \
  X(vkGetImageMemoryRequirements) X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView)             \
  X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout)       \
  X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) X(vkCreateDescriptorPool)                    \
  X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkFreeDescriptorSets) X(vkUpdateDescriptorSets)    \
  X(vkCreateGraphicsPipelines) X(vkDestroyPipeline) X(vkCreateSampler) X(vkDestroySampler)                    \
  X(vkCreateQueryPool) X(vkDestroyQueryPool) X(vkGetQueryPoolResults) X(vkCmdResetQueryPool)                  \
  X(vkCmdWriteTimestamp) X(vkCmdPipelineBarrier) X(vkCmdCopyBuffer) X(vkCmdCopyImageToBuffer)                 \
  X(vkCmdBeginRendering) X(vkCmdEndRendering) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets)                 \
  X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw) X(vkCmdPushConstants) X(vkCmdClearColorImage)

struct VulkanFns {
#define MU_LF_VK_DECLARE(name) PFN_##name name = nullptr;
  MU_LF_VK_FUNCS(MU_LF_VK_DECLARE)
#undef MU_LF_VK_DECLARE
  bool load(VkDevice device, PFN_vkGetDeviceProcAddr gdpa) {
    if (!device || !gdpa) return false;
    bool ok = true;
#define MU_LF_VK_LOAD(name) name = (PFN_##name)gdpa(device, #name); ok = ok && name != nullptr;
    MU_LF_VK_FUNCS(MU_LF_VK_LOAD)
#undef MU_LF_VK_LOAD
    return ok;
  }
};

// What the renderer needs of the caller's device.
struct VulkanContext {
  VkDevice device = VK_NULL_HANDLE;
  PFN_vkGetDeviceProcAddr get_device_proc = nullptr;
  VkPhysicalDeviceMemoryProperties memory{};
  VkPhysicalDeviceLimits limits{};
  uint32_t timestamp_bits = 0;   // the queue family's timestampValidBits (0: no GPU timing)
  int frames = 2;                // frames in flight
  // HLSL (live_fighter_shaders.h) to SPIR-V: vertex or pixel stage, entry point. Empty on failure.
  std::function<std::vector<uint32_t>(const std::string& hlsl, bool vertex, const char* entry, std::string* error)> compile;
};

namespace vk_detail {

struct Buffer {
  VkBuffer buffer = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  void* mapped = nullptr;
  VkDeviceSize size = 0;
};
struct Image {
  VkImage image = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  VkImageView view = VK_NULL_HANDLE;
};

// The device's objects shared by the renderer and the assets it prepared (which may outlive it in
// the live fighters' cache): once the renderer shuts down, an asset going later destroys nothing.
struct Shared {
  std::mutex mutex;
  std::condition_variable idle;
  bool alive = true;
  int busy = 0;   // prepare() calls under way
  VkDevice device = VK_NULL_HANDLE;
  VulkanFns fn;
  VkPhysicalDeviceMemoryProperties memory{};
  VkDescriptorPool pool = VK_NULL_HANDLE;   // under the mutex
  std::set<struct AssetData*> assets;

  int memory_type(uint32_t bits, VkMemoryPropertyFlags want) const {
    for (uint32_t i = 0; i < memory.memoryTypeCount; ++i)
      if ((bits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    return -1;
  }
  bool make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, bool map, Buffer* out) const {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = std::max<VkDeviceSize>(size, 256);
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (fn.vkCreateBuffer(device, &bi, nullptr, &out->buffer) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    fn.vkGetBufferMemoryRequirements(device, out->buffer, &req);
    const int type = memory_type(req.memoryTypeBits, props);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = (uint32_t)type;
    if (type < 0 || fn.vkAllocateMemory(device, &ai, nullptr, &out->memory) != VK_SUCCESS ||
        fn.vkBindBufferMemory(device, out->buffer, out->memory, 0) != VK_SUCCESS ||
        (map && fn.vkMapMemory(device, out->memory, 0, VK_WHOLE_SIZE, 0, &out->mapped) != VK_SUCCESS)) {
      destroy(*out);
      return false;
    }
    out->size = bi.size;
    return true;
  }
  void destroy(Buffer& b) const {
    if (b.buffer) fn.vkDestroyBuffer(device, b.buffer, nullptr);
    if (b.memory) fn.vkFreeMemory(device, b.memory, nullptr);   // unmaps
    b = Buffer{};
  }
  bool make_image(VkFormat format, int w, int h, VkSampleCountFlagBits samples, VkImageUsageFlags usage,
                  VkImageAspectFlags aspect, Image* out) const {
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = {(uint32_t)w, (uint32_t)h, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = samples;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (fn.vkCreateImage(device, &ii, nullptr, &out->image) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    fn.vkGetImageMemoryRequirements(device, out->image, &req);
    const int type = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = (uint32_t)type;
    if (type < 0 || fn.vkAllocateMemory(device, &ai, nullptr, &out->memory) != VK_SUCCESS ||
        fn.vkBindImageMemory(device, out->image, out->memory, 0) != VK_SUCCESS) {
      destroy(*out);
      return false;
    }
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = out->image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange = {aspect, 0, 1, 0, 1};
    if (fn.vkCreateImageView(device, &vi, nullptr, &out->view) != VK_SUCCESS) {
      destroy(*out);
      return false;
    }
    return true;
  }
  void destroy(Image& i) const {
    if (i.view) fn.vkDestroyImageView(device, i.view, nullptr);
    if (i.image) fn.vkDestroyImage(device, i.image, nullptr);
    if (i.memory) fn.vkFreeMemory(device, i.memory, nullptr);
    i = Image{};
  }
  VkDescriptorSet allocate_set(VkDescriptorSetLayout layout) {   // mutex held
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    return fn.vkAllocateDescriptorSets(device, &ai, &set) == VK_SUCCESS ? set : VK_NULL_HANDLE;
  }
};

// One fighter on the GPU: vertices, materials, texture table and texels in one device-local buffer
// (filled from a staging copy on its first draw) and the descriptor set that reads them.
struct AssetData {
  std::shared_ptr<Shared> shared;
  Buffer buffer, staging;
  VkDescriptorSet set = VK_NULL_HANDLE;
  VkDeviceSize size = 0;
  uint32_t opaque_vertices = 0, vertices = 0;
  uint32_t solid_vertices = 0;    // of the opaque ones, first: those no cutout can discard (early depth)
  std::vector<float> skin_boxes;  // shaders::skin_boxes: the posed figure's bounds (the resolve's box)
  bool copied = false;
  ~AssetData() {
    if (!shared) return;
    std::lock_guard<std::mutex> lock(shared->mutex);
    if (!shared->alive) return;   // the renderer destroyed everything at its shutdown
    shared->assets.erase(this);
    if (set) shared->fn.vkFreeDescriptorSets(shared->device, shared->pool, 1, &set);
    shared->destroy(buffer);
    shared->destroy(staging);
  }
};

}  // namespace vk_detail

class VulkanRenderer {
 public:
  static constexpr int kMaxFrames = 4;
  static constexpr VkSampleCountFlagBits kSamples = VK_SAMPLE_COUNT_4_BIT;
  static constexpr VkDeviceSize kPaletteBytes = 1024ull * 96ull;   // 1024 skinning matrices a slot
  static constexpr int kFailCooldownFrames = 120;   // a target that could not be made: asked again two seconds later
  static constexpr VkFormat kColor = VK_FORMAT_R8G8B8A8_UNORM, kDepth = VK_FORMAT_D32_SFLOAT;
  static constexpr VkFormat kAux = VK_FORMAT_R32G32_SFLOAT;   // a colour attachment every device supports

  ~VulkanRenderer() { shutdown(true); }

  // Everything made from the device alone (any thread).
  bool init(const VulkanContext& ctx) {
    ctx_ = ctx;
    frames_ = std::clamp(ctx.frames, 1, kMaxFrames);
    shared_ = std::make_shared<vk_detail::Shared>();
    shared_->device = ctx.device;
    shared_->memory = ctx.memory;
    if (!shared_->fn.load(ctx.device, ctx.get_device_proc)) return fail("device functions");
    fn_ = &shared_->fn;
    const VkPhysicalDeviceLimits& lim = ctx.limits;
    if (!(lim.framebufferColorSampleCounts & kSamples) || !(lim.framebufferDepthSampleCounts & kSamples) ||
        !(lim.sampledImageColorSampleCounts & kSamples) || !(lim.sampledImageDepthSampleCounts & kSamples)) {
      return fail("4x MSAA targets");
    }
    if (lim.maxPerStageDescriptorStorageBuffers < 5 || lim.maxDescriptorSetStorageBuffersDynamic < 1 ||
        lim.maxDescriptorSetUniformBuffersDynamic < 1) {
      return fail("descriptor limits");
    }
    align_ = std::max<VkDeviceSize>({256, lim.minStorageBufferOffsetAlignment, lim.minUniformBufferOffsetAlignment});
    if (!ctx.compile) return fail("no shader compiler");
    // Shaders
    VkShaderModule mvs = VK_NULL_HANDLE, mpo = VK_NULL_HANDLE, mpoe = VK_NULL_HANDLE, mpt = VK_NULL_HANDLE,
                   rvs = VK_NULL_HANDLE, rps = VK_NULL_HANDLE, aps = VK_NULL_HANDLE;
    bool ok = module(shaders::kMesh, true, "VS", &mvs) && module(shaders::kMesh, false, "PS_Opaque", &mpo) &&
              module(shaders::kMesh, false, "PS_OpaqueEarly", &mpoe) && module(shaders::kMesh, false, "PS_Trans", &mpt) &&
              module(shaders::kResolve, true, "VS", &rvs) && module(shaders::kResolve, false, "PS", &rps) &&
              module(shaders::kResolve, false, "AuxPS", &aps);
    if (ok) ok = make_layouts() && make_pipelines(mvs, mpo, mpoe, mpt, rvs, rps, aps);
    for (VkShaderModule m : {mvs, mpo, mpoe, mpt, rvs, rps, aps}) if (m) fn_->vkDestroyShaderModule(ctx.device, m, nullptr);
    if (!ok) return false;
    // The descriptor pool: a set per fighter (its buffers) and per slot target (the resolve's inputs)
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 96},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 96},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4 * 96},
                                    {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 3 * 32}};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pi.maxSets = 96 + 32;
    pi.poolSizeCount = 4;
    pi.pPoolSizes = sizes;
    if (fn_->vkCreateDescriptorPool(ctx.device, &pi, nullptr, &shared_->pool) != VK_SUCCESS) return fail("descriptor pool");
    // Per frame in flight: every slot's palette and its three constant blocks (one a mesh run)
    ring_per_frame_ = (VkDeviceSize)kSlots * (round_up(kPaletteBytes) + 3 * round_up(sizeof(shaders::MeshConstants)));
    if (!shared_->make_buffer(ring_per_frame_ * (VkDeviceSize)frames_,
                              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, true, &ring_)) {
      return fail("upload ring");
    }
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod = 0.0f;
    if (fn_->vkCreateSampler(ctx.device, &si, nullptr, &sampler_) != VK_SUCCESS) return fail("sampler");
    if (ctx.timestamp_bits && ctx.limits.timestampComputeAndGraphics) {
      VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
      qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
      qi.queryCount = (uint32_t)(2 * frames_);
      if (fn_->vkCreateQueryPool(ctx.device, &qi, nullptr, &queries_) != VK_SUCCESS) queries_ = VK_NULL_HANDLE;
      ts_mask_ = ctx.timestamp_bits >= 64 ? ~0ull : ((1ull << ctx.timestamp_bits) - 1ull);
    }
    ready_.store(true, std::memory_order_release);
    return true;
  }

  // init() on a thread of its own (the shader compile takes a while); ready() turns true when done.
  void start_init(const VulkanContext& ctx) {
    if (init_thread_.joinable()) return;
    init_thread_ = std::thread([this, ctx] {
      const auto t0 = std::chrono::steady_clock::now();
      init(ctx);
      init_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      init_done_.store(true, std::memory_order_release);
    });
  }
  bool init_done() const { return init_done_.load(std::memory_order_acquire); }
  double init_ms() const { return init_ms_; }
  bool ready() const { return ready_.load(std::memory_order_acquire); }
  VkSampler sampler() const { return sampler_; }
  // Tests: the resolve covers the whole target (false) or only the posed figure's bounds (true).
  void set_resolve_bounds(bool on) { resolve_bounds_ = on; }

  // The backend goes (the device idle, or lost): the threads end and, with `destroy`, every object
  // made here goes too (the assets still cached elsewhere keep nothing). Without it (the process
  // ends) only the threads are joined. Render thread.
  void shutdown(bool destroy) {
    if (shut_) return;
    shut_ = true;
    if (init_thread_.joinable()) init_thread_.join();
    for (auto& s : targets_) if (s.pending.valid()) s.pending.wait();
    ready_.store(false, std::memory_order_release);
    if (!shared_) return;
    {
      std::unique_lock<std::mutex> lock(shared_->mutex);
      shared_->alive = false;
      shared_->idle.wait(lock, [&] { return shared_->busy == 0; });
    }
    if (!destroy || !fn_) return;
    const VkDevice dev = ctx_.device;
    for (auto& r : retired_) if (r.second) r.second();
    retired_.clear();
    for (auto& v : in_use_) v.clear();
    for (auto& s : targets_) {
      if (s.pending.valid()) { auto t = s.pending.get(); if (t) destroy_target(*t); }
      if (s.cur) destroy_target(*s.cur);
      s.cur.reset();
    }
    for (auto& d : dumps_) for (auto& x : d) shared_->destroy(x.buffer);
    for (vk_detail::AssetData* a : shared_->assets) {
      shared_->destroy(a->buffer);
      shared_->destroy(a->staging);
      a->set = VK_NULL_HANDLE;   // freed with the pool
    }
    shared_->assets.clear();
    shared_->destroy(ring_);
    if (queries_) fn_->vkDestroyQueryPool(dev, queries_, nullptr);
    if (sampler_) fn_->vkDestroySampler(dev, sampler_, nullptr);
    for (VkPipeline p : {pso_opaque_, pso_opaque_early_, pso_trans_, pso_resolve_, pso_aux_})
      if (p) fn_->vkDestroyPipeline(dev, p, nullptr);
    if (mesh_layout_) fn_->vkDestroyPipelineLayout(dev, mesh_layout_, nullptr);
    if (resolve_layout_) fn_->vkDestroyPipelineLayout(dev, resolve_layout_, nullptr);
    if (mesh_set_layout_) fn_->vkDestroyDescriptorSetLayout(dev, mesh_set_layout_, nullptr);
    if (resolve_set_layout_) fn_->vkDestroyDescriptorSetLayout(dev, resolve_set_layout_, nullptr);
    if (shared_->pool) fn_->vkDestroyDescriptorPool(dev, shared_->pool, nullptr);
    shared_->pool = VK_NULL_HANDLE;
  }

  // The worker's preparation of an asset (any thread).
  std::shared_ptr<void> prepare(const Asset& a) const {
    if (!ready() || a.vertices().empty() || !shared_ || a.palette_size() > (int)(kPaletteBytes / 96ull)) return nullptr;
    {
      std::lock_guard<std::mutex> lock(shared_->mutex);
      if (!shared_->alive) return nullptr;
      ++shared_->busy;
    }
    struct Busy {
      vk_detail::Shared* s;
      ~Busy() {
        std::lock_guard<std::mutex> lock(s->mutex);
        --s->busy;
        s->idle.notify_all();
      }
    } busy{shared_.get()};
    using host::hsd_render::LiveFighterMaterial;
    using host::hsd_render::LiveFighterTexture;
    using host::hsd_render::LiveFighterVertex;
    auto g = std::make_shared<vk_detail::AssetData>();
    VkDeviceSize off[5];
    off[0] = 0;
    off[1] = round_up(a.vertices().size() * sizeof(LiveFighterVertex));
    off[2] = round_up(off[1] + std::max<size_t>(1, a.materials().size()) * sizeof(LiveFighterMaterial));
    off[3] = round_up(off[2] + std::max<size_t>(1, a.textures().size()) * sizeof(LiveFighterTexture));
    off[4] = round_up(off[3] + std::max<size_t>(1, a.texels().size()) * 4u);
    g->size = off[4];
    g->vertices = (uint32_t)a.vertices().size();
    g->opaque_vertices = a.opaque_vertex_count();
    vk_detail::Buffer staging, buffer;
    if (!shared_->make_buffer(g->size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, true, &staging)) {
      return nullptr;
    }
    if (!shared_->make_buffer(g->size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, false, &buffer)) {
      shared_->destroy(staging);
      return nullptr;
    }
    uint8_t* p = (uint8_t*)staging.mapped;
    std::memset(p, 0, (size_t)g->size);
    // The opaque triangles that no cutout discards first (drawn with early depth), then the rest
    g->solid_vertices = shaders::order_vertices(a, reinterpret_cast<LiveFighterVertex*>(p + off[0]));
    g->skin_boxes = shaders::skin_boxes(a);
    if (!a.materials().empty()) std::memcpy(p + off[1], a.materials().data(), a.materials().size() * sizeof(LiveFighterMaterial));
    if (!a.textures().empty()) std::memcpy(p + off[2], a.textures().data(), a.textures().size() * sizeof(LiveFighterTexture));
    if (!a.texels().empty()) std::memcpy(p + off[3], a.texels().data(), a.texels().size() * 4u);
    std::lock_guard<std::mutex> lock(shared_->mutex);
    if (!shared_->alive) {
      shared_->destroy(staging);
      shared_->destroy(buffer);
      return nullptr;
    }
    g->set = shared_->allocate_set(mesh_set_layout_);
    if (!g->set) {
      shared_->destroy(staging);
      shared_->destroy(buffer);
      return nullptr;
    }
    VkDescriptorBufferInfo bi[6] = {{ring_.buffer, 0, sizeof(shaders::MeshConstants)},
                                    {ring_.buffer, 0, kPaletteBytes},
                                    {buffer.buffer, off[0], off[1] - off[0]},
                                    {buffer.buffer, off[1], off[2] - off[1]},
                                    {buffer.buffer, off[2], off[3] - off[2]},
                                    {buffer.buffer, off[3], off[4] - off[3]}};
    VkWriteDescriptorSet w[6]{};
    for (int i = 0; i < 6; ++i) {
      w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      w[i].dstSet = g->set;
      w[i].dstBinding = (uint32_t)i;
      w[i].descriptorCount = 1;
      w[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
                            : i == 1 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC
                                     : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      w[i].pBufferInfo = &bi[i];
    }
    shared_->fn.vkUpdateDescriptorSets(shared_->device, 6, w, 0, nullptr);
    g->staging = staging;
    g->buffer = buffer;
    g->shared = shared_;
    shared_->assets.insert(g.get());
    return g;
  }

  // ---- frames ----

  // A frame starts on `cmd` (recording, outside any rendering) with frame index `frame` (0..frames-1),
  // whose last use the GPU has finished: what it kept alive goes, its timer and dumps are read.
  void begin(VkCommandBuffer cmd, int frame) {
    (void)cmd;
    if (!ready()) return;
    frame = std::clamp(frame, 0, frames_ - 1);
    frame_ = frame;
    ++serial_;
    for (auto it = retired_.begin(); it != retired_.end();) {
      if (it->first <= serial_) {
        if (it->second) it->second();
        it = retired_.erase(it);
      } else {
        ++it;
      }
    }
    in_use_[frame].clear();
    read_timer(frame);
    finish_dumps(frame);
  }

  // Something a frame recorded now may still use goes once that frame is done (`fn` runs then).
  void retire(std::function<void()> fn) { retired_.emplace_back(serial_ + (uint64_t)frames_ + 1, std::move(fn)); }

  // ---- slot targets ----

  // Slot i's texture at w x h for the overlay: its view (in SHADER_READ_ONLY_OPTIMAL from this frame
  // on, through `cmd`) when a target of that size is ready, else null while one is made on a thread
  // (the still portrait shows meanwhile). A target replaced goes through retire(). Render thread.
  VkImageView request(VkCommandBuffer cmd, int i, int w, int h) {
    if (!ready() || i < 0 || i >= kSlots || w < 1 || h < 1) return VK_NULL_HANDLE;
    Slot& s = targets_[i];
    if (s.pending.valid() && s.pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      std::shared_ptr<Target> t = s.pending.get();
      if (t) install(cmd, s, std::move(t));
      else s.fail_cooldown = kFailCooldownFrames;   // no room in video memory (or no descriptor): asked again in a while
    }
    if (s.cur && s.cur->w == w && s.cur->h == h) return s.cur->final.view;
    if (!s.pending.valid()) {
      if (s.fail_cooldown > 0) {
        --s.fail_cooldown;
        return VK_NULL_HANDLE;
      }
      s.pending_w = w;
      s.pending_h = h;
      s.pending = std::async(std::launch::async, [this, w, h] { return make_target(w, h); });
    }
    return VK_NULL_HANDLE;
  }
  // The same, made now (tests).
  VkImageView ensure_target(VkCommandBuffer cmd, int i, int w, int h) {
    if (!ready() || i < 0 || i >= kSlots) return VK_NULL_HANDLE;
    Slot& s = targets_[i];
    if (s.pending.valid()) { auto t = s.pending.get(); if (t) destroy_target(*t); }
    if (s.cur && s.cur->w == w && s.cur->h == h) return s.cur->final.view;
    auto t = make_target(w, h);
    if (!t) return VK_NULL_HANDLE;
    install(cmd, s, std::move(t));
    return s.cur->final.view;
  }
  void drop_target(int i) {
    if (i < 0 || i >= kSlots || !targets_[i].cur) return;
    std::shared_ptr<Target> t = std::move(targets_[i].cur);
    retire([this, t] { destroy_target(*t); });
    ++targets_dropped_;
  }
  bool has_target(int i) const { return i >= 0 && i < kSlots && targets_[i].cur; }
  VkImageView target_view(int i) const { return has_target(i) ? targets_[i].cur->final.view : VK_NULL_HANDLE; }
  int targets_live() const {
    int n = 0;
    for (const Slot& s : targets_) n += s.cur ? 1 : 0;
    return n;
  }
  uint64_t targets_made() const { return targets_made_; }

  // ---- drawing ----

  // Records the frame's draws on `cmd` (outside any rendering; leaves no state the caller relies on:
  // the caller binds its own pipeline, sets and viewport afterwards, as every pass of it does).
  // Every slot's mesh first, then every slot's first resolve pass (each pixel's samples once), then
  // the resolves, each only over the posed figure's box (the rest of the picture is cleared).
  void render(VkCommandBuffer cmd, const SlotDraw* draws, int n) {
    const auto t0 = std::chrono::steady_clock::now();
    if (!ready() || !cmd) return;
    const int frame = frame_;
    last_slots_ = 0;
    struct Job {
      const SlotDraw* d;
      vk_detail::AssetData* g;
      Target* t;
      shaders::Rect box;   // the part of the target the resolve covers
    } jobs[kSlots];
    int nj = 0;
    for (int k = 0; k < n && nj < kSlots; ++k) {
      const SlotDraw& d = draws[k];
      if (d.slot < 0 || d.slot >= kSlots || !d.entry || !d.entry->asset || !d.entry->backend) continue;
      Target* t = targets_[d.slot].cur.get();
      if (!t || t->w != d.w || t->h != d.h) continue;
      if (d.entry->asset->palette_size() > (int)(kPaletteBytes / 96ull)) continue;
      auto* g = static_cast<vk_detail::AssetData*>(d.entry->backend.get());
      if (!g || !g->set) continue;
      jobs[nj++] = {&d, g, t, shaders::Rect{0, 0, t->w, t->h}};
    }
    if (!nj) return;
    const bool timed = queries_ != VK_NULL_HANDLE;
    if (timed) {
      fn_->vkCmdResetQueryPool(cmd, queries_, (uint32_t)(2 * frame), 2);
      fn_->vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queries_, (uint32_t)(2 * frame));
    }
    // First draws: the worker's staging copies into video memory
    bool copied = false;
    for (int k = 0; k < nj; ++k) {
      vk_detail::AssetData* g = jobs[k].g;
      if (g->copied) continue;
      VkBufferCopy c{0, 0, g->size};
      fn_->vkCmdCopyBuffer(cmd, g->staging.buffer, g->buffer.buffer, 1, &c);
      vk_detail::Buffer st = g->staging;
      g->staging = vk_detail::Buffer{};
      std::shared_ptr<vk_detail::Shared> sh = shared_;
      retire([sh, st]() mutable { sh->destroy(st); });
      g->copied = true;
      copied = true;
      ++uploads_;
    }
    if (copied) {
      VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
      mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      fn_->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &mb, 0,
                                nullptr, 0, nullptr);
    }
    // The multisampled targets and the resolve's taps for drawing (their last contents are not
    // kept), the textures for the resolve (the overlay sampled them last)
    std::vector<VkImageMemoryBarrier>& ib = barriers_;
    ib.clear();
    for (int k = 0; k < nj; ++k) {
      Target& t = *jobs[k].t;
      ib.push_back(image_barrier(t.color.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT));
      ib.push_back(image_barrier(t.depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                                 VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
                                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT));
      ib.push_back(image_barrier(t.aux.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT));
      ib.push_back(image_barrier(t.final.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_ACCESS_SHADER_READ_BIT,
                                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT));
    }
    fn_->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                              VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                  VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                              0, 0, nullptr, 0, nullptr, (uint32_t)ib.size(), ib.data());
    uint8_t* ring = (uint8_t*)ring_.mapped + ring_per_frame_ * (VkDeviceSize)frame;
    const VkDeviceSize ring_base = ring_per_frame_ * (VkDeviceSize)frame;
    VkDeviceSize ring_at = 0;
    std::vector<float>& pal = palette_scratch_;
    // 1. Each slot's mesh into its multisampled targets
    for (int k = 0; k < nj; ++k) {
      const SlotDraw& d = *jobs[k].d;
      vk_detail::AssetData* g = jobs[k].g;
      Target& t = *jobs[k].t;
      const Asset& a = *d.entry->asset;
      in_use_[frame].push_back(d.entry->backend);
      // The pose and the constants (one block a run: its first vertex in up_v.w)
      pal.resize((size_t)std::max(1, a.palette_size()) * 24u);
      a.evaluate_skin_matrices(d.tau, pal.data());
      const VkDeviceSize pal_off = ring_at;
      std::memcpy(ring + pal_off, pal.data(), (size_t)a.palette_size() * 96u);
      ring_at += round_up(kPaletteBytes);
      shaders::MeshConstants mc = shaders::mesh_constants(a.shading(), t.w, t.h);
      if (resolve_bounds_) {
        shaders::Rect box;
        const int np = std::min(a.palette_size(), (int)(kPaletteBytes / 96ull));
        if (shaders::figure_rect(g->skin_boxes, pal.data(), np, mc, t.w, t.h, shaders::resolve_margin(a.shading(), t.h), &box))
          jobs[k].box = box;
      }
      VkDeviceSize cb_off[3];
      const uint32_t bases[3] = {0u, g->solid_vertices, g->opaque_vertices};
      for (int c = 0; c < 3; ++c) {
        mc.up_v[3] = (float)bases[c];
        cb_off[c] = ring_at;
        std::memcpy(ring + cb_off[c], &mc, sizeof mc);
        ring_at += round_up(sizeof mc);
      }

      VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      ca.imageView = t.color.view;
      ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      ca.clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
      VkRenderingAttachmentInfo da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      da.imageView = t.depth.view;
      da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
      da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      da.clearValue.depthStencil = {1.0f, 0};
      VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
      ri.renderArea = {{0, 0}, {(uint32_t)t.w, (uint32_t)t.h}};
      ri.layerCount = 1;
      ri.colorAttachmentCount = 1;
      ri.pColorAttachments = &ca;
      ri.pDepthAttachment = &da;
      fn_->vkCmdBeginRendering(cmd, &ri);
      set_view(cmd, t.w, t.h);
      auto run = [&](VkPipeline pso, int block, uint32_t count) {
        const uint32_t dyn[2] = {(uint32_t)(ring_base + cb_off[block]), (uint32_t)(ring_base + pal_off)};
        fn_->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pso);
        fn_->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mesh_layout_, 0, 1, &g->set, 2, dyn);
        fn_->vkCmdDraw(cmd, count, 1, 0, 0);
      };
      if (g->solid_vertices) run(pso_opaque_early_, 0, g->solid_vertices);
      if (g->opaque_vertices > g->solid_vertices) run(pso_opaque_, 1, g->opaque_vertices - g->solid_vertices);
      if (g->vertices > g->opaque_vertices) run(pso_trans_, 2, g->vertices - g->opaque_vertices);
      fn_->vkCmdEndRendering(cmd);
    }
    // The samples for the resolve's passes
    ib.clear();
    for (int k = 0; k < nj; ++k) {
      Target& t = *jobs[k].t;
      ib.push_back(image_barrier(t.color.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                 VK_ACCESS_SHADER_READ_BIT));
      ib.push_back(image_barrier(t.depth.image, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                                 VK_ACCESS_SHADER_READ_BIT));
    }
    fn_->vkCmdPipelineBarrier(cmd,
                              VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                  VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                              VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, (uint32_t)ib.size(), ib.data());
    // 2. Each pixel's samples once (nearest depth, coverage) for the resolve's neighbour taps: the
    // AO's 12 and G&W's edge's 121 read one texel each instead of every sample. The whole picture is
    // cleared to "nothing here" (the AO's taps reach past the figure's box)
    for (int k = 0; k < nj; ++k) {
      Target& t = *jobs[k].t;
      VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      ca.imageView = t.aux.view;
      ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
      ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      ca.clearValue.color = {{1.0f, 0.0f, 0.0f, 0.0f}};
      VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
      ri.renderArea = {{0, 0}, {(uint32_t)t.w, (uint32_t)t.h}};
      ri.layerCount = 1;
      ri.colorAttachmentCount = 1;
      ri.pColorAttachments = &ca;
      fn_->vkCmdBeginRendering(cmd, &ri);
      set_view(cmd, t.w, t.h, &jobs[k].box);
      fn_->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pso_aux_);
      fn_->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, resolve_layout_, 0, 1, &t.set, 0, nullptr);
      const shaders::ResolveConstants rc = shaders::resolve_constants(jobs[k].d->entry->asset->shading(), t.w, t.h, 4);
      fn_->vkCmdPushConstants(cmd, resolve_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rc, &rc);
      fn_->vkCmdDraw(cmd, 3, 1, 0, 0);
      fn_->vkCmdEndRendering(cmd);
    }
    ib.clear();
    for (int k = 0; k < nj; ++k) {
      ib.push_back(image_barrier(jobs[k].t->aux.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                 VK_ACCESS_SHADER_READ_BIT));
    }
    fn_->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                              nullptr, 0, nullptr, (uint32_t)ib.size(), ib.data());
    // 3. The resolve of each slot into its texture, over the figure's box (the rest cleared)
    for (int k = 0; k < nj; ++k) {
      const SlotDraw& d = *jobs[k].d;
      Target& t = *jobs[k].t;
      const bool partial = jobs[k].box.partial(t.w, t.h);
      VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
      ca.imageView = t.final.view;
      ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      ca.loadOp = partial ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;   // all of it written otherwise
      ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
      ca.clearValue.color = {{0.0f, 0.0f, 0.0f, 0.0f}};
      VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
      ri.renderArea = {{0, 0}, {(uint32_t)t.w, (uint32_t)t.h}};
      ri.layerCount = 1;
      ri.colorAttachmentCount = 1;
      ri.pColorAttachments = &ca;
      fn_->vkCmdBeginRendering(cmd, &ri);
      set_view(cmd, t.w, t.h, &jobs[k].box);
      fn_->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pso_resolve_);
      fn_->vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, resolve_layout_, 0, 1, &t.set, 0, nullptr);
      const shaders::ResolveConstants rc = shaders::resolve_constants(d.entry->asset->shading(), t.w, t.h, 4,
                                                                      jobs[k].g->vertices > jobs[k].g->opaque_vertices);
      fn_->vkCmdPushConstants(cmd, resolve_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof rc, &rc);
      fn_->vkCmdDraw(cmd, 3, 1, 0, 0);
      fn_->vkCmdEndRendering(cmd);
      ++last_slots_;
      note_drawn(d);   // the overlay may show this texture (a slot skipped shows the still portrait)
    }
    ib.clear();
    for (int k = 0; k < nj; ++k) {
      Target& t = *jobs[k].t;
      ib.push_back(image_barrier(t.final.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                 VK_ACCESS_SHADER_READ_BIT));
    }
    fn_->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                              nullptr, 0, nullptr, (uint32_t)ib.size(), ib.data());
    for (int k = 0; k < nj; ++k) record_dump(cmd, *jobs[k].d, *jobs[k].t, frame);
    if (timed) {
      fn_->vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries_, (uint32_t)(2 * frame + 1));
      timer_pending_[frame] = true;
    }
    meter_.add_rt(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
  }

  void take_averages(double* rt, double* rt_max, double* gpu, int* frames) { meter_.take(rt, rt_max, gpu, frames); }
  double render_us() const { return meter_.rt_us; }
  double gpu_us() const { return meter_.gpu_us; }
  int slots_drawn() const { return last_slots_; }
  uint64_t uploads() const { return uploads_; }

  using PngWriter = bool (*)(const char* path, int w, int h, const uint8_t* rgba);
  void dump_next(int slot, const std::string& path, PngWriter writer) {
    if (slot < 0 || slot >= kSlots) return;
    dump_want_[slot] = path;
    writer_ = writer;
  }
  // Tests: the frame's timer and dumps are read now (the caller has waited for the GPU).
  void flush(int frame) {
    frame = std::clamp(frame, 0, frames_ - 1);
    read_timer(frame);
    finish_dumps(frame);
  }
  const std::string& error() const { return error_; }
  const std::string& shader_error() const { return shader_error_; }
  void (*log_)(const char*) = nullptr;

 private:
  struct Target {
    vk_detail::Image color, depth, final;
    vk_detail::Image aux;                   // single sample: nearest depth and coverage (the resolve's taps)
    VkDescriptorSet set = VK_NULL_HANDLE;   // the resolve's three inputs
    int w = 0, h = 0;
  };
  struct Slot {
    std::shared_ptr<Target> cur;
    std::future<std::shared_ptr<Target>> pending;
    int pending_w = 0, pending_h = 0;
    int fail_cooldown = 0;   // frames (requests) left before a target is asked for again after a failure
  };
  struct Dump {
    vk_detail::Buffer buffer;
    std::string path;
    int w = 0, h = 0;
  };

  VkDeviceSize round_up(VkDeviceSize v) const { return (v + align_ - 1) / align_ * align_; }
  bool fail(const char* what) {
    error_ = what;
    ready_.store(false, std::memory_order_release);
    return false;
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
  bool module(const char* src, bool vertex, const char* entry, VkShaderModule* out) {
    std::string err;
    std::vector<uint32_t> words = ctx_.compile(src, vertex, entry, &err);
    if (words.empty()) {
      shader_error_ = std::string(entry) + ": " + err.substr(0, 600);
      return fail("shader compile");
    }
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = words.size() * 4u;
    mi.pCode = words.data();
    if (fn_->vkCreateShaderModule(ctx_.device, &mi, nullptr, out) != VK_SUCCESS) return fail("shader module");
    return true;
  }
  bool make_layouts() {
    const VkDevice dev = ctx_.device;
    VkDescriptorSetLayoutBinding mb[6]{};
    for (int i = 0; i < 6; ++i) {
      mb[i].binding = (uint32_t)i;
      mb[i].descriptorCount = 1;
      mb[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
      mb[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
                             : i == 1 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC
                                      : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 6;
    li.pBindings = mb;
    if (fn_->vkCreateDescriptorSetLayout(dev, &li, nullptr, &mesh_set_layout_) != VK_SUCCESS) return fail("set layout");
    VkDescriptorSetLayoutBinding rb[3]{};
    for (int i = 0; i < 3; ++i) {
      rb[i].binding = (uint32_t)i;
      rb[i].descriptorCount = 1;
      rb[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
      rb[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    }
    li.bindingCount = 3;
    li.pBindings = rb;
    if (fn_->vkCreateDescriptorSetLayout(dev, &li, nullptr, &resolve_set_layout_) != VK_SUCCESS) return fail("set layout");
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &mesh_set_layout_;
    if (fn_->vkCreatePipelineLayout(dev, &pl, nullptr, &mesh_layout_) != VK_SUCCESS) return fail("pipeline layout");
    VkPushConstantRange pc{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(shaders::ResolveConstants)};
    pl.pSetLayouts = &resolve_set_layout_;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &pc;
    if (fn_->vkCreatePipelineLayout(dev, &pl, nullptr, &resolve_layout_) != VK_SUCCESS) return fail("pipeline layout");
    return true;
  }
  bool make_pipelines(VkShaderModule mvs, VkShaderModule mpo, VkShaderModule mpoe, VkShaderModule mpt, VkShaderModule rvs,
                      VkShaderModule rps, VkShaderModule aps) {
    VkPipelineShaderStageCreateInfo st[2]{};
    for (auto& s : st) s.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = kSamples;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState ba{};
    ba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;
    const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    const VkFormat color = kColor;
    VkPipelineRenderingCreateInfo rinfo{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rinfo.colorAttachmentCount = 1;
    rinfo.pColorAttachmentFormats = &color;
    rinfo.depthAttachmentFormat = kDepth;
    VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pi.pNext = &rinfo;
    pi.stageCount = 2;
    pi.pStages = st;
    pi.pVertexInputState = &vin;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vp;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &cb;
    pi.pDynamicState = &dy;
    pi.layout = mesh_layout_;
    const VkDevice dev = ctx_.device;
    st[0].module = mvs;
    st[0].pName = "VS";
    st[1].module = mpo;
    st[1].pName = "PS_Opaque";
    if (fn_->vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pi, nullptr, &pso_opaque_) != VK_SUCCESS) return fail("opaque pipeline");
    st[1].module = mpoe;
    st[1].pName = "PS_OpaqueEarly";
    if (fn_->vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pi, nullptr, &pso_opaque_early_) != VK_SUCCESS)
      return fail("early opaque pipeline");
    st[1].module = mpt;
    st[1].pName = "PS_Trans";
    ds.depthWriteEnable = VK_FALSE;
    ba.blendEnable = VK_TRUE;
    ba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.colorBlendOp = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    ba.alphaBlendOp = VK_BLEND_OP_ADD;
    if (fn_->vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pi, nullptr, &pso_trans_) != VK_SUCCESS) return fail("translucent pipeline");
    // The resolve: one sample, no depth
    ba = VkPipelineColorBlendAttachmentState{};
    ba.colorWriteMask = 0xF;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    ds.depthTestEnable = VK_FALSE;
    ds.depthWriteEnable = VK_FALSE;
    rinfo.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
    pi.pDepthStencilState = nullptr;
    pi.layout = resolve_layout_;
    st[0].module = rvs;
    st[0].pName = "VS";
    st[1].module = rps;
    st[1].pName = "PS";
    if (fn_->vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pi, nullptr, &pso_resolve_) != VK_SUCCESS) return fail("resolve pipeline");
    // Its first pass: each pixel's nearest depth and coverage
    const VkFormat aux_format = kAux;
    rinfo.pColorAttachmentFormats = &aux_format;
    st[1].module = aps;
    st[1].pName = "AuxPS";
    if (fn_->vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pi, nullptr, &pso_aux_) != VK_SUCCESS) return fail("resolve taps pipeline");
    return true;
  }
  // A slot's targets (any thread: the pool is shared under its mutex).
  std::shared_ptr<Target> make_target(int w, int h) {
    auto t = std::make_shared<Target>();
    const vk_detail::Shared& sh = *shared_;
    if (!sh.make_image(kColor, w, h, kSamples, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &t->color) ||
        !sh.make_image(kDepth, w, h, kSamples, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_DEPTH_BIT, &t->depth) ||
        !sh.make_image(kColor, w, h, VK_SAMPLE_COUNT_1_BIT,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &t->final) ||
        !sh.make_image(kAux, w, h, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &t->aux)) {
      destroy_target(*t);
      return nullptr;
    }
    {
      std::lock_guard<std::mutex> lock(shared_->mutex);
      if (shared_->alive) t->set = shared_->allocate_set(resolve_set_layout_);
    }
    if (!t->set) {
      destroy_target(*t);
      return nullptr;
    }
    VkDescriptorImageInfo ii[3] = {{VK_NULL_HANDLE, t->color.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                   {VK_NULL_HANDLE, t->depth.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                   {VK_NULL_HANDLE, t->aux.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet wr[3]{};
    for (int i = 0; i < 3; ++i) {
      wr[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      wr[i].dstSet = t->set;
      wr[i].dstBinding = (uint32_t)i;
      wr[i].descriptorCount = 1;
      wr[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
      wr[i].pImageInfo = &ii[i];
    }
    fn_->vkUpdateDescriptorSets(ctx_.device, 3, wr, 0, nullptr);
    t->w = w;
    t->h = h;
    return t;
  }
  void destroy_target(Target& t) {
    if (t.set) {
      std::lock_guard<std::mutex> lock(shared_->mutex);
      if (shared_->pool) fn_->vkFreeDescriptorSets(ctx_.device, shared_->pool, 1, &t.set);
      t.set = VK_NULL_HANDLE;
    }
    shared_->destroy(t.color);
    shared_->destroy(t.depth);
    shared_->destroy(t.final);
    shared_->destroy(t.aux);
  }
  // A new target in slot s: its texture cleared to nothing and readable from this frame on.
  void install(VkCommandBuffer cmd, Slot& s, std::shared_ptr<Target> t) {
    VkImageMemoryBarrier b = image_barrier(t->final.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    fn_->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
                              1, &b);
    const VkClearColorValue clear{{0.0f, 0.0f, 0.0f, 0.0f}};
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    fn_->vkCmdClearColorImage(cmd, t->final.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &range);
    b = image_barrier(t->final.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    fn_->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0,
                              nullptr, 1, &b);
    if (s.cur) {
      std::shared_ptr<Target> old = std::move(s.cur);
      retire([this, old] { destroy_target(*old); });
      ++targets_dropped_;
    }
    s.cur = std::move(t);
    s.fail_cooldown = 0;
    ++targets_made_;
  }
  static VkImageMemoryBarrier image_barrier(VkImage image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to,
                                            VkAccessFlags src, VkAccessFlags dst) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = src;
    b.dstAccessMask = dst;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {aspect, 0, 1, 0, 1};
    return b;
  }
  void set_view(VkCommandBuffer cmd, int w, int h, const shaders::Rect* box = nullptr) {
    // Upright as Direct3D's: y up in clip space is the top row
    const VkViewport v{0.0f, (float)h, (float)w, -(float)h, 0.0f, 1.0f};
    VkRect2D sc{{0, 0}, {(uint32_t)w, (uint32_t)h}};
    if (box) sc = {{box->left, box->top}, {(uint32_t)std::max(0, box->right - box->left), (uint32_t)std::max(0, box->bottom - box->top)}};
    fn_->vkCmdSetViewport(cmd, 0, 1, &v);
    fn_->vkCmdSetScissor(cmd, 0, 1, &sc);
  }
  void read_timer(int frame) {
    if (!queries_ || !timer_pending_[frame]) return;
    timer_pending_[frame] = false;
    uint64_t ts[2] = {};
    if (fn_->vkGetQueryPoolResults(ctx_.device, queries_, (uint32_t)(2 * frame), 2, sizeof ts, ts, sizeof(uint64_t),
                                   VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) {
      return;
    }
    const uint64_t a = ts[0] & ts_mask_, e = ts[1] & ts_mask_;
    if (e > a) meter_.add_gpu((double)(e - a) * (double)ctx_.limits.timestampPeriod / 1000.0);
  }
  void record_dump(VkCommandBuffer cmd, const SlotDraw& d, Target& t, int frame) {
    std::string& want = dump_want_[d.slot];
    if (want.empty() || !writer_) return;
    Dump dump;
    if (!shared_->make_buffer((VkDeviceSize)t.w * t.h * 4u, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, true, &dump.buffer)) {
      say("live fighter vulkan: no readback buffer for %s", want.c_str());
      want.clear();
      return;
    }
    VkImageMemoryBarrier b = image_barrier(t.final.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                           VK_ACCESS_TRANSFER_READ_BIT);
    fn_->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                              VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {(uint32_t)t.w, (uint32_t)t.h, 1};
    fn_->vkCmdCopyImageToBuffer(cmd, t.final.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dump.buffer.buffer, 1, &c);
    b = image_barrier(t.final.image, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT);
    fn_->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0,
                              nullptr, 1, &b);
    dump.path = want;
    dump.w = t.w;
    dump.h = t.h;
    dumps_[frame].push_back(std::move(dump));
    want.clear();
  }
  void finish_dumps(int frame) {
    for (Dump& d : dumps_[frame]) {
      if (writer_ && d.buffer.mapped) writer_(d.path.c_str(), d.w, d.h, (const uint8_t*)d.buffer.mapped);
      shared_->destroy(d.buffer);
    }
    dumps_[frame].clear();
  }

  VulkanContext ctx_;
  std::shared_ptr<vk_detail::Shared> shared_;
  const VulkanFns* fn_ = nullptr;
  int frames_ = 2, frame_ = 0;
  VkDeviceSize align_ = 256;
  std::thread init_thread_;
  std::atomic<bool> init_done_{false}, ready_{false};
  double init_ms_ = 0.0;
  bool shut_ = false;
  std::string error_, shader_error_;
  VkDescriptorSetLayout mesh_set_layout_ = VK_NULL_HANDLE, resolve_set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout mesh_layout_ = VK_NULL_HANDLE, resolve_layout_ = VK_NULL_HANDLE;
  VkPipeline pso_opaque_ = VK_NULL_HANDLE, pso_opaque_early_ = VK_NULL_HANDLE, pso_trans_ = VK_NULL_HANDLE,
             pso_resolve_ = VK_NULL_HANDLE, pso_aux_ = VK_NULL_HANDLE;
  bool resolve_bounds_ = true;
  VkSampler sampler_ = VK_NULL_HANDLE;
  vk_detail::Buffer ring_;
  VkDeviceSize ring_per_frame_ = 0;
  VkQueryPool queries_ = VK_NULL_HANDLE;
  uint64_t ts_mask_ = ~0ull;
  bool timer_pending_[kMaxFrames] = {};
  Slot targets_[kSlots];
  uint64_t serial_ = 0;
  std::vector<std::pair<uint64_t, std::function<void()>>> retired_;
  std::vector<std::shared_ptr<void>> in_use_[kMaxFrames];
  std::vector<VkImageMemoryBarrier> barriers_;
  std::vector<Dump> dumps_[kMaxFrames];
  std::string dump_want_[kSlots];
  PngWriter writer_ = nullptr;
  std::vector<float> palette_scratch_;
  shaders::CostMeter meter_;
  int last_slots_ = 0;
  uint64_t uploads_ = 0, targets_made_ = 0, targets_dropped_ = 0;
};

}  // namespace gx::live_fighter
