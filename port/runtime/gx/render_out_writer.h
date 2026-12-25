// The file side of a render to a file (render_out.h), shared by the renderers that have one: a
// thread that writes the pictures in order, so the thread drawing the game never waits on the
// encoder reading the pipe, and the count that keeps the file at exactly one picture per replay frame.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "render_out.h"
#include <array>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <fcntl.h>
#endif

namespace gx::render_out {

class Writer {
 public:
  ~Writer() {
    if (!thread_.joinable()) return;
    { std::lock_guard<std::mutex> lock(mutex_); stop_ = true; }
    cv_.notify_all();
    thread_.join();
    if (file_) std::fclose(file_);
  }
  // Opens the file (or named pipe) for pictures of `bytes` each. False: it could not be opened.
  bool open(const std::string& path, size_t bytes) {
    file_ = std::fopen(path.c_str(), "wb");
    if (!file_) return false;
    std::setvbuf(file_, nullptr, _IONBF, 0);   // one write per picture; nothing is left in a buffer at exit
#ifdef F_SETPIPE_SZ
    fcntl(fileno(file_), F_SETPIPE_SZ, 1 << 20);   // a named pipe: fewer, larger hand-overs to the encoder
#endif
    bytes_ = bytes;
    for (auto& b : pool_) b.resize(bytes);
    thread_ = std::thread([this] { run(); });
    return true;
  }
  bool is_open() const { return file_ != nullptr; }
  bool have() const { return newest_ != nullptr; }
  // Where the next picture goes: a buffer the writer thread does not hold. Waits while the encoder is behind.
  uint8_t* buffer() {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this] { return queue_.size() < pool_.size() - 1; });
    next_ = (next_ + 1) % pool_.size();
    return pool_[next_].data();
  }
  // The picture in `picture` (from buffer()) is the newest; it is written `copies` times (0: kept only, for repeat()).
  void queue(const uint8_t* picture, unsigned copies) {
    std::lock_guard<std::mutex> lock(mutex_);
    newest_ = picture;
    if (copies) { queue_.emplace_back(picture, copies); cv_.notify_all(); }
  }
  // The newest picture again (a replay frame the game showed nothing new for).
  void repeat(unsigned copies) {
    if (!copies || !newest_) return;
    std::unique_lock<std::mutex> lock(mutex_);
    if (!queue_.empty() && queue_.back().first == newest_) { queue_.back().second += copies; return; }
    cv_.wait(lock, [this] { return queue_.size() < pool_.size() - 1; });
    queue_.emplace_back(newest_, copies);
    cv_.notify_all();
  }
  // Every queued picture is in the file.
  void drain() {
    if (!file_) return;
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this] { return queue_.empty(); });
    std::fflush(file_);
  }

 private:
  void run() {
    for (;;) {
      std::pair<const uint8_t*, unsigned> job;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return !queue_.empty() || stop_; });
        if (queue_.empty()) return;
        job = queue_.front();   // stays queued while it is written: its buffer is not reused, and drain() waits for it
      }
      for (unsigned i = 0; i < job.second && !failed_; ++i)
        if (std::fwrite(job.first, 1, bytes_, file_) != bytes_) {
          failed_ = true;   // the reader went away (the encoder stopped): keep playing, write no more
          std::fprintf(stderr, "render: writing the picture failed\n");
        }
      {
        std::lock_guard<std::mutex> lock(mutex_);
        // More copies of this picture may have been asked for meanwhile: those go on the next pass.
        if (queue_.front().second > job.second && !failed_) queue_.front().second -= job.second;
        else queue_.pop_front();
      }
      cv_.notify_all();
    }
  }
  FILE* file_ = nullptr;
  size_t bytes_ = 0, next_ = 0;
  std::array<std::vector<uint8_t>, 4> pool_;
  const uint8_t* newest_ = nullptr;
  std::deque<std::pair<const uint8_t*, unsigned>> queue_;   // pictures to write, each this many times
  std::mutex mutex_; std::condition_variable cv_; std::thread thread_;
  bool stop_ = false, failed_ = false;
};

// What a picture about to be shown means for the file. `repeats`: frames before this one that had no
// picture of their own (the newest picture is written again for each). `copies`: how many frames this
// picture is (0: outside the clip, or already counted). `counted` is the caller's count of frames
// accounted for; `tail` its count of frames after the replay's last (--replay-after-end).
struct Plan { unsigned repeats = 0, copies = 0; bool inside = false; };
inline Plan plan(uint64_t& counted, uint32_t& tail_count, bool have_picture) {
  if (tail.load(std::memory_order_relaxed) && emitting.load(std::memory_order_relaxed)) {
    if (tail_count < uint32_t(tail_frames.load())) { ++tail_count; frames.fetch_add(1, std::memory_order_relaxed); }
    else if (emitting.exchange(false)) { if (auto done = tail_done.load()) done(); }
  }
  const uint64_t want = frames.load(std::memory_order_relaxed);
  Plan p; p.inside = emitting.load(std::memory_order_relaxed);
  const uint64_t repeat_to = p.inside ? (want ? want - 1 : 0) : want;
  if (have_picture && counted < repeat_to) { p.repeats = unsigned(repeat_to - counted); counted = repeat_to; }
  if (p.inside && counted < want) { p.copies = unsigned(want - counted); counted = want; }
  return p;
}

}  // namespace gx::render_out
