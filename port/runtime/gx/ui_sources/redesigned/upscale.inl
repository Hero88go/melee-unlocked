// Load-time enlargement of menu disc art (fighter portraits, select-screen head icons, stage
// previews) for the optional Redesigned UI. The disc holds this art at 64x56 and 136x188; drawn at
// 2 to 4 times that size with the plain bilinear sampler it reads soft and shows blocky alpha
// edges. Each image is enlarged once, on a worker thread, with a Lanczos-3 filter on premultiplied
// colour (no dark fringes at the cutout edge), then given a light unsharp mask and a firmer alpha
// edge. The native texture is shown until the enlarged one is ready, so no menu frame waits.
// Stock icons are pixel art and keep sharp-bilinear (DIRECTION.md 3.8); they do not come here.
// Original code; no third-party scaler source.
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <condition_variable>
#include <deque>
#include <thread>

namespace gx::redesigned::assets {

// Off with MELEE_TEST_RUI_NO_UPSCALE=1 (before/after captures). MELEE_TEST_RUI_UPSCALE_SYNC=1 runs
// the work on the calling thread so a headless render shows the result on its first frame.
inline bool upscale_enabled() {
  static const bool on = [] { const char* v = host::test_env::getenv("MELEE_TEST_RUI_NO_UPSCALE"); return !(v && *v == '1'); }();
  return on;
}
inline bool upscale_sync() {
  static const bool on = [] { const char* v = host::test_env::getenv("MELEE_TEST_RUI_UPSCALE_SYNC"); return v && *v == '1'; }();
  return on;
}

namespace upscale_detail {

inline float lanczos3(float x) {
  x = std::fabs(x);
  if (x < 1e-6f) return 1.0f;
  if (x >= 3.0f) return 0.0f;
  constexpr float kPi = 3.14159265358979f;
  const float px = kPi * x;
  return 3.0f * std::sin(px) * std::sin(px / 3.0f) / (px * px);
}

// One separable Lanczos-3 pass along x (horizontal) or y, enlarging by an integer factor.
// `src` and `dst` are premultiplied RGBA floats.
inline void lanczos_pass(const std::vector<float>& src, int sw, int sh, int k, bool horizontal,
                         std::vector<float>& dst) {
  const int dw = horizontal ? sw * k : sw;
  const int dh = horizontal ? sh : sh * k;
  dst.assign((size_t)dw * dh * 4, 0.0f);
  const int n = horizontal ? sw : sh;
  // The k output phases share one weight set each.
  std::vector<std::array<float, 6>> wts((size_t)k);
  std::vector<int> base((size_t)k);
  for (int p = 0; p < k; ++p) {
    const float center = (p + 0.5f) / k - 0.5f;   // source-space offset of this phase
    const int b = (int)std::floor(center) - 2;
    float sum = 0.0f;
    for (int t = 0; t < 6; ++t) sum += (wts[p][t] = lanczos3(center - (float)(b + t)));
    for (int t = 0; t < 6; ++t) wts[p][t] /= sum;
    base[p] = b;
  }
  const int lines = horizontal ? sh : sw;
  for (int l = 0; l < lines; ++l) {
    for (int i = 0; i < n; ++i) {
      for (int p = 0; p < k; ++p) {
        float acc[4] = {0, 0, 0, 0};
        for (int t = 0; t < 6; ++t) {
          const int s = std::clamp(i + base[p] + t, 0, n - 1);
          const size_t si = horizontal ? ((size_t)l * sw + s) * 4 : ((size_t)s * sw + l) * 4;
          const float w = wts[p][t];
          acc[0] += src[si] * w; acc[1] += src[si + 1] * w; acc[2] += src[si + 2] * w; acc[3] += src[si + 3] * w;
        }
        const int o = i * k + p;
        const size_t di = horizontal ? ((size_t)l * dw + o) * 4 : ((size_t)o * dw + l) * 4;
        dst[di] = acc[0]; dst[di + 1] = acc[1]; dst[di + 2] = acc[2]; dst[di + 3] = acc[3];
      }
    }
  }
}

// 3x3-tap separable blur (weights 1 2 1) used by the unsharp mask, applied `passes` times.
inline void soft_blur(std::vector<float>& img, int w, int h, int passes) {
  std::vector<float> tmp(img.size());
  for (int pass = 0; pass < passes; ++pass) {
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x)
        for (int c = 0; c < 4; ++c) {
          const int x0 = std::max(x - 1, 0), x1 = std::min(x + 1, w - 1);
          tmp[((size_t)y * w + x) * 4 + c] = 0.25f * img[((size_t)y * w + x0) * 4 + c] +
                                            0.5f * img[((size_t)y * w + x) * 4 + c] +
                                            0.25f * img[((size_t)y * w + x1) * 4 + c];
        }
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x)
        for (int c = 0; c < 4; ++c) {
          const int y0 = std::max(y - 1, 0), y1 = std::min(y + 1, h - 1);
          img[((size_t)y * w + x) * 4 + c] = 0.25f * tmp[((size_t)y0 * w + x) * 4 + c] +
                                            0.5f * tmp[((size_t)y * w + x) * 4 + c] +
                                            0.25f * tmp[((size_t)y1 * w + x) * 4 + c];
        }
  }
}

}  // namespace upscale_detail

// Enlarges `in` by the integer factor `k` (2 to 4). Returns `in` unchanged for k < 2.
inline DecodedImage upscale_art(const DecodedImage& in, int k) {
  using namespace upscale_detail;
  if (k < 2 || in.w <= 0 || in.h <= 0 || in.rgba.size() != (size_t)in.w * in.h * 4u) return in;
  std::vector<float> pm((size_t)in.w * in.h * 4);
  for (size_t i = 0; i < (size_t)in.w * in.h; ++i) {
    const float a = in.rgba[i * 4 + 3] / 255.0f;
    pm[i * 4 + 0] = in.rgba[i * 4 + 0] / 255.0f * a;
    pm[i * 4 + 1] = in.rgba[i * 4 + 1] / 255.0f * a;
    pm[i * 4 + 2] = in.rgba[i * 4 + 2] / 255.0f * a;
    pm[i * 4 + 3] = a;
  }
  std::vector<float> wide, big;
  lanczos_pass(pm, in.w, in.h, k, true, wide);
  lanczos_pass(wide, in.w * k, in.h, k, false, big);
  const int w = in.w * k, h = in.h * k;
  // Unsharp mask on the premultiplied image: blur radius about one source pixel.
  std::vector<float> blur = big;
  soft_blur(blur, w, h, k >= 3 ? 2 : 1);
  constexpr float kAmount = 0.55f;
  DecodedImage out;
  out.w = w;
  out.h = h;
  out.rgba.resize((size_t)w * h * 4);
  for (size_t i = 0; i < (size_t)w * h; ++i) {
    float px[4];
    for (int c = 0; c < 4; ++c) px[c] = big[i * 4 + c] + kAmount * (big[i * 4 + c] - blur[i * 4 + c]);
    // Firmer cutout edge: a gentle contrast curve on alpha around one half.
    float a = std::clamp(px[3], 0.0f, 1.0f);
    a = std::clamp((a - 0.5f) * 1.35f + 0.5f, 0.0f, 1.0f);
    const float src_a = std::max(std::clamp(px[3], 0.0f, 1.0f), 1e-4f);
    for (int c = 0; c < 3; ++c) {
      const float straight = std::clamp(px[c] / src_a, 0.0f, 1.0f);
      out.rgba[i * 4 + c] = (uint8_t)std::lround(straight * 255.0f);
    }
    out.rgba[i * 4 + 3] = (uint8_t)std::lround(a * 255.0f);
  }
  return out;
}

// One enlargement request. The worker fills `out` and then sets `done`.
struct UpscaleJob {
  DecodedImage in;
  int k = 1;
  DecodedImage out;
  std::atomic<bool> done{false};
};

// A single background worker: art is enlarged one image at a time, in request order, so a burst of
// 26 select-screen icons never starves the game threads. Lives for the whole process.
class UpscaleWorker {
 public:
  static UpscaleWorker& get() {
    static UpscaleWorker* w = new UpscaleWorker();   // never destroyed: the thread is detached
    return *w;
  }
  void submit(std::shared_ptr<UpscaleJob> job) {
    {
      std::lock_guard<std::mutex> lock(mu_);
      queue_.push_back(std::move(job));
    }
    cv_.notify_one();
  }

 private:
  UpscaleWorker() { std::thread([this] { run(); }).detach(); }
  void run() {
    for (;;) {
      std::shared_ptr<UpscaleJob> job;
      {
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait(lock, [this] { return !queue_.empty(); });
        job = std::move(queue_.front());
        queue_.pop_front();
      }
      // A job nobody holds any more (bank cleared, disc changed) is skipped.
      if (job.use_count() > 1) job->out = upscale_art(job->in, job->k);
      job->done.store(true, std::memory_order_release);
    }
  }
  std::mutex mu_;
  std::condition_variable cv_;
  std::deque<std::shared_ptr<UpscaleJob>> queue_;
};

}  // namespace gx::redesigned::assets
