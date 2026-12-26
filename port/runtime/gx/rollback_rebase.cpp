// SPDX-License-Identifier: GPL-2.0-or-later
#include "rollback_rebase.h"
#include "gx_core.h"
#include "subframe.h"
#include "Geometry.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
namespace gx {
namespace {
using NativeMelee::Matrix;
using NativeMelee::Multiply;
using Chain = std::shared_ptr<const AuthoredPose>;

Matrix matrix_of(const float* p) { Matrix m; std::memcpy(m.data(), p, sizeof(float) * 12); return m; }
bool finite(const float* v, size_t n) { for (size_t i = 0; i < n; ++i) if (!std::isfinite(v[i])) return false; return true; }
bool close(const Matrix& a, const Matrix& b) {
  for (int k = 0; k < 12; ++k) if (!(std::abs(a[k] - b[k]) <= 0.002f * (1 + std::abs(b[k])))) return false;
  return true;
}
bool inverse(const Matrix& m, Matrix& o) {
  const double det = m[0] * (double(m[5]) * m[10] - double(m[6]) * m[9]) - m[1] * (double(m[4]) * m[10] - double(m[6]) * m[8]) +
                     m[2] * (double(m[4]) * m[9] - double(m[5]) * m[8]);
  if (!std::isfinite(det) || std::abs(det) < 1e-12) return false;
  const int rows[3][2] = {{1, 2}, {2, 0}, {0, 1}};
  for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
    const int a = rows[j][0], b = rows[j][1], c = rows[i][0], d = rows[i][1];
    o[i * 4 + j] = float((double(m[a * 4 + c]) * m[b * 4 + d] - double(m[a * 4 + d]) * m[b * 4 + c]) / det);
  }
  for (int i = 0; i < 3; ++i) o[i * 4 + 3] = -(o[i * 4] * m[3] + o[i * 4 + 1] * m[7] + o[i * 4 + 2] * m[11]);
  return true;
}
// The matrix rows a draw's vertices use, and the draw's rows moved by one transform (its normals with them).
uint64_t position_rows(const Frame& f, const DrawCall& d) {
  uint64_t rows = 0;
  if (d.components & VB_HAS_POSMTXIDX) {
    for (uint32_t v = 0; v < d.vertex_count; ++v) { const uint32_t r = f.vertices[d.first_vertex + v].posmtx; if (r + 3 <= 64) rows |= 1ull << r; }
  } else if ((d.matrix_index_a & 63) + 3 <= 64) rows |= 1ull << (d.matrix_index_a & 63);
  return rows;
}
bool move_rows(DrawCall& d, uint64_t rows, const Matrix& by) {
  Matrix inv;
  return apply_carry(by.data(), inverse(by, inv) ? inv.data() : nullptr, d.posMatrices, d.normalMatrices, rows, d.posMatrices, d.normalMatrices);
}

struct Rebase {
  const std::shared_ptr<const CorrectedScene> scene;
  // Joint identity to its place in scene->joints plus one, open addressing: looked up for every joint of every chain.
  std::vector<std::pair<uint32_t, uint32_t>> ids;
  uint32_t mask = 0;
  static uint32_t spread(uint32_t id) { return (id * 2654435761u) >> 15; }
  uint32_t find(uint32_t id) const {
    for (uint32_t at = spread(id) & mask;; at = (at + 1) & mask) if (!ids[at].second || ids[at].first == id) return ids[at].second;
  }
  // The chains of the shown frame, each once (a fighter's draws share them), and for each the same object when nothing on
  // it moved, a new one, or null when a joint of it is gone.
  std::vector<const Chain*> shown_chains;
  std::vector<Chain> chains;
  std::vector<uint32_t> places;   // open addressing: an index into shown_chains plus one
  uint32_t place_mask = 0;
  std::atomic<bool> moved{false};

  std::vector<Chain> keep;   // per draw of the shown frame: its pose, alive until the draws are done
  uint64_t sequence = 0;     // of that frame

  explicit Rebase(std::shared_ptr<const CorrectedScene> s) : scene(std::move(s)) {
    uint32_t size = 64;
    while (size < scene->joints.size() * 4) size *= 2;
    ids.assign(size, {0, 0}); mask = size - 1;
    tracks_seen.reset(new std::atomic<uint8_t>[scene->joints.size()]());
    for (uint32_t i = 0; i < scene->joints.size(); ++i) {
      uint32_t at = spread(scene->joints[i].generation) & mask;
      while (ids[at].second && ids[at].first != scene->joints[i].generation) at = (at + 1) & mask;
      if (!ids[at].second) ids[at] = {scene->joints[i].generation, i + 1};
    }
  }
  std::unique_ptr<std::atomic<uint8_t>[]> tracks_seen;   // per joint: its tracks compared already (1 the same, 2 not): every chain of a fighter has them
  bool same(const AuthoredJoint& a, uint32_t at) {
    const MuNativePoseJoint& b = scene->joints[at];
    if (a.flags != b.flags || a.anim_flags != b.anim_flags || a.tracks.size() != b.track_count ||
        std::memcmp(a.scale.data(), b.scale, sizeof b.scale) || std::memcmp(a.rotation.data(), b.rotation, sizeof b.rotation) ||
        std::memcmp(a.quat.data(), b.quaternion, sizeof b.quaternion) || std::memcmp(a.translation.data(), b.translation, sizeof b.translation) ||
        a.frame != b.frame || a.rate != b.rate || a.end != b.end || a.rewind != b.rewind) return false;
    uint8_t seen = tracks_seen[at].load(std::memory_order_relaxed);
    if (!seen) tracks_seen[at].store(seen = same_tracks(a, b) ? 1 : 2, std::memory_order_relaxed);
    return seen == 1;
  }
  bool same_tracks(const AuthoredJoint& a, const MuNativePoseJoint& b) const {
    for (uint32_t t = 0; t < b.track_count; ++t) {
      const MuNativePoseTrack& k = scene->tracks[b.first_track + t];
      const auto& w = a.tracks[t];
      if (w.start_frame != k.start_frame || w.channel != k.channel || w.value_format != k.value_format || w.slope_format != k.slope_format ||
          w.size() != k.byte_length || (k.byte_length && std::memcmp(w.data(), scene->bytes.data() + k.byte_offset, k.byte_length))) return false;
    }
    return true;
  }
  AuthoredJoint joint(const MuNativePoseJoint& b) const {
    AuthoredJoint j;
    j.generation = b.generation; j.flags = b.flags; j.anim_flags = b.anim_flags;
    std::copy_n(b.scale, 3, j.scale.begin()); std::copy_n(b.rotation, 3, j.rotation.begin());
    std::copy_n(b.translation, 3, j.translation.begin()); std::copy_n(b.quaternion, 4, j.quat.begin());
    j.quaternion = (b.flags & 0x20000u) != 0;
    j.frame = b.frame; j.rate = b.rate; j.end = b.end; j.rewind = b.rewind;
    j.tracks.reserve(b.track_count);
    for (uint32_t t = 0; t < b.track_count; ++t) {
      const MuNativePoseTrack& k = scene->tracks[b.first_track + t];
      NativeMelee::PackedTrack w;
      w.start_frame = k.start_frame; w.channel = k.channel; w.value_format = k.value_format; w.slope_format = k.slope_format;
      if (k.byte_length) { w.view = scene->bytes.data() + k.byte_offset; w.view_size = k.byte_length; }
      j.tracks.push_back(w);
    }
    return j;
  }
  uint32_t place_of(const AuthoredPose* c) const {
    const uint64_t key = (uint64_t)(uintptr_t)c;
    uint32_t at = spread((uint32_t)(key >> 4) ^ (uint32_t)(key >> 36)) & place_mask;
    while (places[at] && shown_chains[places[at] - 1]->get() != c) at = (at + 1) & place_mask;
    return at;
  }
  void add(const Chain& c) {
    if (!c) return;
    if (places.empty() || shown_chains.size() * 4 >= places.size()) {
      const size_t size = places.empty() ? 2048 : places.size() * 2;
      places.assign(size, 0); place_mask = (uint32_t)size - 1;
      for (uint32_t i = 0; i < shown_chains.size(); ++i) places[place_of(shown_chains[i]->get())] = i + 1;
    }
    uint32_t& place = places[place_of(c.get())];
    if (!place) { shown_chains.push_back(&c); place = (uint32_t)shown_chains.size(); }
  }
  const Chain& chain(const Chain& shown) const { return chains[places[place_of(shown.get())] - 1]; }
  // Every chain of the shown frame once, against the corrected joints, on the solver's workers.
  void take(const Frame& shown) {
    sequence = shown.sequence;
    keep.resize(shown.draws.size());
    for (size_t i = 0; i < shown.draws.size(); ++i) {
      keep[i] = shown.draws[i].authored_pose;
      const AuthoredPose* p = keep[i].get();
      if (!p || scene->still(shown.draws[i].owner_player) || (i && keep[i - 1] == keep[i])) continue;
      add(p->chain); add(p->right_chain_m); add(p->right_chain_x);
      for (const AuthoredSlot& s : p->slots) for (const AuthoredBone& b : s.bones) add(b.chain);
    }
    chains.resize(shown_chains.size());
    solver_parallel(shown_chains.size(), [&](size_t begin, size_t end) { for (size_t i = begin; i < end; ++i) chains[i] = corrected(*shown_chains[i]); });
  }
  Chain corrected(const Chain& shown) {
    Chain result = shown;
    bool changed = false;
    std::vector<uint32_t> at;
    at.reserve(shown->joints.size());
    for (const AuthoredJoint& j : shown->joints) {
      const uint32_t found = find((uint32_t)j.generation);
      if (!found || !j.constraints.empty()) { moved = true; return nullptr; }
      at.push_back(found - 1);
      changed = changed || !same(j, found - 1);
    }
    if (changed) {
      moved = true;
      auto pose = std::make_shared<AuthoredPose>();
      // The tracks are views into the scene's bytes: the pose keeps the scene alive.
      pose->track_bytes = std::shared_ptr<const uint8_t[]>(scene, scene->bytes.data());
      pose->joints.reserve(at.size());
      for (const uint32_t i : at) pose->joints.push_back(joint(scene->joints[i]));
      // The worlds are worked out here: the game has set up only the joints its own rules read. The same arithmetic has
      // to give the shown frame's worlds, which the game did make, or the chain has something in it this cannot do.
      std::vector<std::array<float, 12>> worlds;
      bool fits = authored_chain_worlds(shown->joints, worlds) && close(worlds.back(), shown->joints.back().world) &&
                  authored_chain_worlds(pose->joints, worlds);
      for (size_t i = 0; fits && i < worlds.size(); ++i) { pose->joints[i].world = worlds[i]; fits = finite(worlds[i].data(), 12); }
      if (fits) result = std::move(pose); else result = nullptr;
    }
    return result;
  }
};

// What sample_authored_envelope loads per matrix slot, before the view.
bool envelope_slots(const AuthoredPose& p, std::vector<Matrix>& out) {
  Matrix right = NativeMelee::Identity();
  const bool has_right = p.right_kind != 0;
  if (has_right) {
    if (!p.right_chain_m || !p.right_chain_x) return false;
    const Matrix wm = p.right_chain_m->joints.back().world, wx = p.right_chain_x->joints.back().world, env = matrix_of(p.right_envelope.data());
    Matrix inv;
    if (p.right_kind == 1) { if (!inverse(env, right)) return false; }
    else { if (!inverse(p.right_kind == 2 ? wx : Multiply(wx, env), inv)) return false; right = Multiply(inv, wm); }
  }
  out.clear();
  for (const AuthoredSlot& slot : p.slots) {
    Matrix blend{};
    for (const AuthoredBone& b : slot.bones) {
      if (!b.chain) return false;
      const bool bare = slot.bones.size() == 1 && b.weight >= 1.0f - 1.1920929e-7f && !has_right;
      const Matrix w = b.chain->joints.back().world, m = bare ? w : Multiply(w, matrix_of(b.envelope.data()));
      for (int k = 0; k < 12; ++k) blend[k] += b.weight * m[k];
    }
    out.push_back(has_right ? Multiply(blend, right) : blend);
  }
  return !out.empty();
}

// The corrected frame does not have this draw as the shown one did: it pairs with nothing, and the frame's own holds.
void lose(DrawCall& d) { d.object_generation = ~0ull; d.identity = ~d.identity; d.authored_pose.reset(); }
}  // namespace

namespace {
std::unique_ptr<Rebase> g_prepared, g_used;   // presentation thread only; the used one is freed between presents
std::mutex g_early_mutex;
std::shared_ptr<const CorrectedScene> g_early;
std::atomic<bool> g_early_waiting{false};
}  // namespace

void hand_over_correction(std::shared_ptr<const CorrectedScene> scene) {
  std::lock_guard<std::mutex> lock(g_early_mutex);
  g_early = std::move(scene);
  g_early_waiting.store(true, std::memory_order_release);
}

void prepare_rebase(const Frame& shown) {
  g_used.reset();
  if (!g_early_waiting.load(std::memory_order_acquire)) return;
  std::shared_ptr<const CorrectedScene> scene;
  {
    std::lock_guard<std::mutex> lock(g_early_mutex);
    if (g_early && g_early->shown_sequence > shown.sequence) return;   // the frame it is about has not been taken yet
    scene = std::move(g_early);
    g_early_waiting.store(false, std::memory_order_relaxed);
  }
  if (!scene || scene->shown_sequence != shown.sequence || !scene->has_true) return;
  g_prepared = std::make_unique<Rebase>(std::move(scene));
  g_prepared->take(shown);
}

RebaseStats& rebase_stats() { static RebaseStats s; return s; }

bool add_corrected_snapshot(const MuNativePoseSnapshot& s, CorrectedScene& scene) {
  if (!s.has_view || !finite(s.view, 12) || (s.quake & ~MU_NATIVE_POSE_VIEW_SHIFT_MASK) || !finite(s.quake_shift, 2)) return false;
  if (s.kind == MU_NATIVE_POSE_SHOWN_VIEW) {
    std::copy_n(s.view, 12, scene.shown_view.begin()); scene.shown_quake = s.quake;
    scene.shown_shift = {s.quake_shift[0], s.quake_shift[1]}; scene.has_shown = true;
    return true;
  }
  if (s.kind != MU_NATIVE_POSE_CORRECTED || s.joint_count > MU_NATIVE_POSE_MAX_TOTAL_JOINTS || s.track_count > MU_NATIVE_POSE_MAX_TRACKS ||
      s.track_byte_count > MU_NATIVE_POSE_MAX_TRACK_BYTES || (s.joint_count && !s.joints) || (s.track_count && !s.tracks) ||
      (s.track_byte_count && !s.track_bytes)) return false;
  std::copy_n(s.view, 12, scene.true_view.begin()); scene.true_quake = s.quake;
  scene.true_shift = {s.quake_shift[0], s.quake_shift[1]};
  const uint32_t track0 = (uint32_t)scene.tracks.size(), byte0 = (uint32_t)scene.bytes.size();
  for (uint32_t i = 0; i < s.joint_count; ++i) {
    MuNativePoseJoint j = s.joints[i];
    if (j.first_track > s.track_count || j.track_count > s.track_count - j.first_track || j.track_count > 32) return false;
    if (!j.generation || !finite(j.scale, 3) || !finite(j.rotation, 3) || !finite(j.translation, 3) || !finite(j.quaternion, 4) ||
        !std::isfinite(j.frame) || !std::isfinite(j.rate) || !std::isfinite(j.end) || !std::isfinite(j.rewind)) continue;
    j.first_track += track0;
    scene.joints.push_back(j);
  }
  for (uint32_t t = 0; t < s.track_count; ++t) {
    MuNativePoseTrack k = s.tracks[t];
    if (k.byte_offset > s.track_byte_count || k.byte_length > s.track_byte_count - k.byte_offset) return false;
    k.byte_offset += byte0;
    scene.tracks.push_back(k);
  }
  if (s.track_byte_count) scene.bytes.insert(scene.bytes.end(), s.track_bytes, s.track_bytes + s.track_byte_count);
  scene.has_true = true;
  return true;
}

bool rebase_previous(Frame& prev, Frame& cur) {
  static const bool on = [] { const char* v = std::getenv("MELEE_ROLLBACK_REBASE"); return !(v && *v == '0'); }();
  const std::shared_ptr<const CorrectedScene> scene = std::move(cur.correction);
  cur.correction.reset();
  if (!on || !scene || !scene->has_shown || !scene->has_true || !cur.rollback_known || cur.hard_cut || prev.sequence + 1 != cur.sequence) return false;
  const auto started = std::chrono::steady_clock::now();
  RebaseStats& stats = rebase_stats();
  // Mostly done already (prepare_rebase), unless this thread had no moment for it since.
  std::unique_ptr<Rebase> work = std::move(g_prepared);
  if (!work || work->scene != scene || work->sequence != prev.sequence || work->keep.size() != prev.draws.size()) {
    work = std::make_unique<Rebase>(scene);
    work->take(prev);
  } else ++stats.prepared;
  const Rebase& to = *work;

  const bool view_moved = scene->shown_view != scene->true_view || scene->shown_quake != scene->true_quake || scene->shown_shift != scene->true_shift;
  const Matrix shown_view = scene->shown_view, true_view = scene->true_view;
  Matrix shown_inverse;
  if (!inverse(shown_view, shown_inverse)) return false;
  const Matrix view_step = Multiply(true_view, shown_inverse);
  // Cameras the corrected frame also draws with, unchanged (the HUD's): they are not the match camera and stay.
  std::vector<std::array<float, 12>> steady;
  if (view_moved)
    for (const DrawCall& d : cur.draws)
      if (d.authored_pose && d.authored_pose->has_view && d.authored_pose->view != true_view &&
          std::find(steady.begin(), steady.end(), d.authored_pose->view) == steady.end() && steady.size() < 16) steady.push_back(d.authored_pose->view);
  const DrawCall* scene_draw = frame_scene_draw(prev);
  uint32_t scene_projection[7] = {};
  if (scene_draw) std::memcpy(scene_projection, &scene_draw->xf_regs[0x20], sizeof scene_projection);

  std::atomic<uint64_t> all_moved{0}, all_lost{0};
  const auto move_draws = [&](size_t begin, size_t end) {
    std::vector<Matrix> was_slots, now_slots;
    uint64_t moved = 0, lost = 0;
    for (size_t i = begin; i < end; ++i) {
      DrawCall& d = prev.draws[i];
      const Chain shown = d.authored_pose;
      if (!shown) {
        // Nothing says where it stood: in the world, seen through the match camera, as scenery is.
        if (view_moved && scene_draw && d.xf_regs[0x26] == 0 && !std::memcmp(&d.xf_regs[0x20], scene_projection, sizeof scene_projection) &&
            move_rows(d, position_rows(prev, d), view_step)) ++moved;
        continue;
      }
      // Its camera.
      std::array<float, 12> view = shown->view;
      std::array<float, 2> shift = shown->quake_shift;
      bool quake = shown->quake, view_changed = false;
      if (view_moved && shown->has_view) {
        if (shown->view == scene->shown_view) { view = scene->true_view; shift = scene->true_shift; quake = scene->true_quake != 0; view_changed = true; }
        else if (shown->model_shift) {   // the match camera with this model's own shake on it: the same shake on the corrected one
          const Matrix own = Multiply(matrix_of(shown->view.data()), shown_inverse), v = Multiply(own, true_view);
          std::copy(v.begin(), v.end(), view.begin());
          for (int k = 0; k < 2; ++k) shift[k] += scene->true_shift[k] - scene->shown_shift[k];
          view_changed = true;
        } else if (std::find(steady.begin(), steady.end(), shown->view) == steady.end()) {   // the match camera mirrored or moved in the world (a reflection)
          const Matrix v = Multiply(true_view, Multiply(shown_inverse, matrix_of(shown->view.data())));
          std::copy(v.begin(), v.end(), view.begin());
          view_changed = true;
        }
      }
      // Its bones.
      bool gone = false, pose_changed = false;
      const bool still = scene->still(d.owner_player);
      auto pose = std::shared_ptr<AuthoredPose>();
      const auto swap_chain = [&](const Chain& from, const auto& put) {
        if (!from || gone || still) return;
        Chain now = to.chain(from);
        if (!now) { gone = true; return; }
        if (now == from) return;
        if (!pose) pose = std::make_shared<AuthoredPose>(*shown);
        put(std::move(now)); pose_changed = true;
      };
      if (shown->envelope) {
        swap_chain(shown->right_chain_m, [&](Chain c) { pose->right_chain_m = std::move(c); });
        swap_chain(shown->right_chain_x, [&](Chain c) { pose->right_chain_x = std::move(c); });
        for (size_t s = 0; s < shown->slots.size(); ++s)
          for (size_t b = 0; b < shown->slots[s].bones.size(); ++b)
            swap_chain(shown->slots[s].bones[b].chain, [&](Chain c) { pose->slots[s].bones[b].chain = std::move(c); });
      } else if (shown->chain) swap_chain(shown->chain, [&](Chain c) { pose->chain = std::move(c); });
      else gone = true;
      if (gone) { lose(d); ++lost; continue; }
      if (!pose_changed && !view_changed) continue;
      if (!pose) pose = std::make_shared<AuthoredPose>(*shown);
      pose->view = view; pose->quake_shift = shift; pose->quake = quake || pose->model_shift;
      // Its matrices: the ones the game would have loaded.
      const Matrix before_view = shown->has_view ? matrix_of(shown->view.data()) : NativeMelee::Identity();
      const Matrix after_view = shown->has_view ? matrix_of(view.data()) : NativeMelee::Identity();
      bool fits = true;
      if (shown->envelope) {
        fits = envelope_slots(*shown, was_slots) && envelope_slots(*pose, now_slots) && was_slots.size() == now_slots.size() && was_slots.size() <= 10;
        float pos[256], nrm[96];
        std::memcpy(pos, d.posMatrices, sizeof pos); std::memcpy(nrm, d.normalMatrices, sizeof nrm);
        for (size_t s = 0; fits && s < now_slots.size(); ++s) {
          const Matrix m = Multiply(after_view, now_slots[s]);
          Matrix inv;
          fits = close(Multiply(before_view, was_slots[s]), matrix_of(d.posMatrices + 12 * s)) && finite(m.data(), 12) && inverse(m, inv);
          if (!fits) break;
          std::memcpy(pos + 12 * s, m.data(), sizeof(float) * 12);
          if (9 * s + 9 <= 96) for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) nrm[9 * s + r * 3 + c] = inv[c * 4 + r];
        }
        if (fits) { std::memcpy(d.posMatrices, pos, sizeof pos); std::memcpy(d.normalMatrices, nrm, sizeof nrm); }
      } else {
        Matrix inv;
        fits = inverse(Multiply(before_view, matrix_of(shown->chain->joints.back().world.data())), inv) &&
               move_rows(d, position_rows(prev, d), Multiply(Multiply(after_view, matrix_of(pose->chain->joints.back().world.data())), inv));
      }
      if (!fits) { lose(d); ++lost; continue; }
      d.authored_pose = std::move(pose);
      ++moved;
    }
    all_moved += moved; all_lost += lost;
  };
  // Only a camera that moved touches most of the draws. A few are done sooner here than the workers wake up.
  if (view_moved) solver_parallel(prev.draws.size(), move_draws); else move_draws(0, prev.draws.size());
  const uint64_t moved = all_moved;
  uint64_t lost = all_lost;
  const bool changed = to.moved || view_moved || cur.rollback_moved;
  if (cur.rollback_moved) {
    // Particles rewrite their points every tick, and the corrected ones are not known: this tick they go with the camera.
    for (DrawCall& d : prev.draws) if (d.owner_player == kEffectOwner && !d.authored_pose) { lose(d); ++lost; }
  }
  cur.discontinuous = false;
  cur.rebased = true;
  g_used = std::move(work);
  const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
  ++stats.frames; stats.unchanged += !changed; stats.draws += moved; stats.lost += lost;
  stats.seconds += took; stats.worst = std::max(stats.worst, took);
  return true;
}
}  // namespace gx
