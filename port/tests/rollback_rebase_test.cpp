// After an online rollback the shown frame is put on the timeline that really happened (rollback_rebase.h): the picture
// after it has to be the one a match without the rollback draws, for every part: body, turned head, skin, item, stage, HUD.
#include "Geometry.h"
#include "rollback_rebase.h"
#include "subframe.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
namespace {
using NativeMelee::Matrix;
using NativeMelee::Multiply;
using Pose = std::shared_ptr<gx::AuthoredPose>;
void check(bool ok, const char* what) { if (!ok) { std::printf("FAIL: %s\n", what); std::fflush(stdout); std::exit(1); } }

struct State {   // what the game has at the end of a frame
  float x = 0, head = 0, item = 0, camera = 0;
};
std::array<float, 12> view_of(const State& s, bool hud = false) {
  std::array<float, 12> v{1, 0, 0, hud ? 0 : -s.camera, 0, 1, 0, -10, 0, 0, 1, hud ? -50.0f : -200.0f};
  return v;
}
gx::AuthoredJoint joint(uint64_t id, float x, float y, float turn) {
  gx::AuthoredJoint j;
  j.generation = id; j.flags = 8; j.scale = {1, 1, 1}; j.translation = {x, y, 0}; j.rotation = {0, turn, 0};
  j.quat = {0, turn, 0, 0};
  return j;
}
std::vector<gx::AuthoredJoint> joints_of(const State& s) {   // 1 root, 2 neck under it, 3 the item, 4 the HUD's
  return {joint(1, s.x, 0, 0), joint(2, 0, 12, s.head), joint(3, s.item, 5, 0), joint(4, 7, 7, 0)};
}
Pose chain(const std::vector<gx::AuthoredJoint>& all, std::initializer_list<int> which) {
  auto p = std::make_shared<gx::AuthoredPose>();
  for (int i : which) p->joints.push_back(all[(size_t)i]);
  std::vector<std::array<float, 12>> worlds;
  check(gx::authored_chain_worlds(p->joints, worlds), "worlds of a plain chain");
  for (size_t i = 0; i < worlds.size(); ++i) p->joints[i].world = worlds[i];
  return p;
}
Matrix m12(const std::array<float, 12>& a) { Matrix m; std::copy(a.begin(), a.end(), m.begin()); return m; }

gx::Frame frame(uint64_t sequence, const State& s) {
  gx::Frame f;
  f.sequence = sequence; f.scene_major = 8; f.scene_minor = 2;
  const auto all = joints_of(s);
  const Pose body = chain(all, {0}), head = chain(all, {0, 1}), item = chain(all, {2}), hud = chain(all, {3});
  const auto add = [&](uint8_t owner, uint64_t id, const Pose& c, const std::array<float, 12>& view, bool posed) {
    gx::DrawCall d{};
    d.primitive = 0x90; d.identity = id; d.object_generation = id; d.owner_player = owner;
    d.first_vertex = (uint32_t)f.vertices.size(); d.vertex_count = 3;
    for (int k = 0; k < 3; ++k) { gx::Vertex v{}; v.pos[0] = (float)k; v.pos[1] = k == 1 ? 2.0f : 0.0f; f.vertices.push_back(v); }
    const float p[7] = {2, 0, 2, 0, -1, -1, 0};
    std::memcpy(&d.xf_regs[0x20], p, sizeof p); d.xf_regs[0x26] = 0;
    const Matrix m = Multiply(m12(view), c ? m12(c->joints.back().world) : NativeMelee::Identity());
    std::memcpy(d.posMatrices, m.data(), 48);
    for (int k = 0; k < 9; ++k) d.normalMatrices[k] = k % 4 == 0 ? 1.0f : 0.0f;
    if (posed) { auto a = std::make_shared<gx::AuthoredPose>(); a->chain = c; a->has_view = true; a->view = view; d.authored_pose = a; }
    f.draws.push_back(d);
  };
  add(0, 100, body, view_of(s), true);
  add(0, 101, head, view_of(s), true);
  add(0xFD, 102, item, view_of(s), true);
  add(0xFF, 103, nullptr, view_of(s), false);          // scenery: the camera is all that moves it
  add(0xFF, 104, hud, view_of(s, true), true);         // a HUD camera of its own
  {   // a skinned piece between the two bones, one slot of two bones and one of one
    gx::DrawCall d = f.draws[0];
    d.identity = d.object_generation = 105;
    auto a = std::make_shared<gx::AuthoredPose>();
    a->envelope = true; a->has_view = true; a->view = view_of(s);
    const std::array<float, 12> bind{1, 0, 0, 0, 0, 1, 0, -12, 0, 0, 1, 0};
    a->slots = {{{{body, 0.5f, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}}, {head, 0.5f, bind}}}, {{{head, 1.0f, bind}}}};
    Matrix blend{};
    const Matrix b = m12(body->joints.back().world), h = Multiply(m12(head->joints.back().world), m12(bind));
    for (int k = 0; k < 12; ++k) blend[k] = 0.5f * b[k] + 0.5f * h[k];
    const Matrix s0 = Multiply(m12(view_of(s)), blend), s1 = Multiply(m12(view_of(s)), m12(head->joints.back().world));
    std::memcpy(d.posMatrices, s0.data(), 48); std::memcpy(d.posMatrices + 12, s1.data(), 48);
    d.authored_pose = a;
    f.draws.push_back(d);
  }
  return f;
}
// What the game hands over: the shown camera, and the corrected frame's camera and joints (without one of them, `missing`).
std::shared_ptr<gx::CorrectedScene> correction(const State& shown, const State& truth, uint64_t missing = 0) {
  auto scene = std::make_shared<gx::CorrectedScene>();
  MuNativePoseSnapshot s{};
  s.kind = MU_NATIVE_POSE_SHOWN_VIEW; s.has_view = 1;
  auto v = view_of(shown); std::copy(v.begin(), v.end(), s.view);
  check(gx::add_corrected_snapshot(s, *scene), "the shown camera is taken in");
  std::vector<MuNativePoseJoint> list;
  for (const auto& j : joints_of(truth)) {
    if (j.generation == missing) continue;
    MuNativePoseJoint n{};
    n.generation = (uint32_t)j.generation; n.flags = j.flags;
    std::copy(j.scale.begin(), j.scale.end(), n.scale); std::copy(j.rotation.begin(), j.rotation.end(), n.rotation);
    std::copy(j.translation.begin(), j.translation.end(), n.translation); std::copy(j.quat.begin(), j.quat.end(), n.quaternion);
    list.push_back(n);   // `world` left at zero: the game has not set it up for every joint
  }
  v = view_of(truth); std::copy(v.begin(), v.end(), s.view);
  s.kind = MU_NATIVE_POSE_CORRECTED;
  s.joints = list.data(); s.joint_count = 2;           // in two parts, as a crowded frame comes
  check(gx::add_corrected_snapshot(s, *scene), "the first joints are taken in");
  s.joints = list.data() + 2; s.joint_count = (uint32_t)list.size() - 2;
  check(gx::add_corrected_snapshot(s, *scene), "the other joints are taken in");
  return scene;
}
float apart(const gx::DrawMatrices& a, const gx::DrawMatrices& b) { float most = 0; for (int k = 0; k < 24; ++k) most = std::max(most, std::abs(a.pos[k] - b.pos[k])); return most; }
}  // namespace

int main() {
  // The opponent was predicted to run on; they had stopped and turned their head, and the item and the camera went another way.
  const State shown{6.0f, 0.1f, 30.0f, 2.0f}, truth{3.0f, 0.4f, 26.0f, 1.0f}, next{3.5f, 0.6f, 25.0f, 1.2f};
  const gx::Frame right = frame(10, truth), cur_plain = frame(11, next);
  std::vector<gx::DrawMatrices> want, got, old;
  gx::SubFrameSolver plain; plain.set_frames(&right, &cur_plain);

  gx::Frame prev = frame(10, shown), cur = frame(11, next);
  cur.discontinuous = cur.rollback_known = true; cur.rollback_moved = 0x81; cur.correction = correction(shown, truth);
  gx::SubFrameSolver mixed; mixed.set_frames(&prev, &cur); mixed.build(0.7, false, old, true);   // the frame as it was drawn before
  check(gx::rebase_previous(prev, cur), "a checked rollback is taken in");
  check(cur.rebased && !cur.discontinuous && !cur.correction, "the frame is an ordinary neighbour now");
  for (size_t i = 0; i < prev.draws.size(); ++i)
    for (int k = 0; k < 24; ++k) check(std::abs(prev.draws[i].posMatrices[k] - right.draws[i].posMatrices[k]) < 2e-3f, "every draw's matrices are the ones the game would have loaded");
  float worst = 0, before = 0;
  for (const double t : {0.0, 0.3, 0.7, 1.0}) {
    gx::SubFrameSolver s; s.set_frames(&prev, &cur);
    plain.build(t, false, want, true); s.build(t, false, got, true);
    for (size_t i = 0; i < want.size(); ++i) worst = std::max(worst, apart(want[i], got[i]));
    if (t == 0.7) for (size_t i = 0; i < want.size(); ++i) before = std::max(before, apart(want[i], old[i]));
  }
  std::printf("rollback rebase: the picture is %g from the one without a rollback (before: %g)\n", worst, before);
  check(worst < 0.01f, "body, head, skin, item, stage and HUD are drawn as without the rollback");
  check(before > 0.1f, "the test would catch the old picture");
  // Interpolate shows the corrected frame's step too.
  { gx::SubFrameSolver s; s.set_frames(&prev, &cur); plain.build(0.5, true, want, true); s.build(0.5, true, got, true);
    for (size_t i = 0; i < want.size(); ++i) check(apart(want[i], got[i]) < 0.01f, "Interpolate blends on the corrected timeline"); }

  // A rollback that changed nothing leaves the shown frame alone.
  { gx::Frame p = frame(10, shown), c = frame(11, next); std::vector<const gx::AuthoredPose*> was; for (auto& d : p.draws) was.push_back(d.authored_pose.get());
    c.rollback_known = true; c.correction = correction(shown, shown);
    check(gx::rebase_previous(p, c), "an unchanged rollback is taken in");
    for (size_t i = 0; i < p.draws.size(); ++i) check(p.draws[i].authored_pose.get() == was[i], "nothing is rebuilt when nothing moved"); }
  // Most of the work done between two presents, before the next frame is there: the same picture. Work for another frame is not used.
  for (const uint64_t about : {uint64_t(10), uint64_t(9)}) {
    gx::Frame p = frame(10, shown), c = frame(11, next); c.discontinuous = c.rollback_known = true; c.rollback_moved = 0x81;
    auto scene = correction(shown, truth); scene->shown_sequence = about; c.correction = scene;
    const uint64_t ready = gx::rebase_stats().prepared;
    gx::hand_over_correction(scene); gx::prepare_rebase(p);
    check(gx::rebase_previous(p, c), "a rollback prepared early is taken in");
    check(gx::rebase_stats().prepared == ready + (about == 10), "the early work is used for its own frame only");
    for (size_t i = 0; i < p.draws.size(); ++i)
      for (int k = 0; k < 24; ++k) check(p.draws[i].posMatrices[k] == prev.draws[i].posMatrices[k], "prepared early or not, the same matrices");
  }
  // Only the camera and the item moved: the fighter's joints are not looked at, and it is seen through the right camera.
  { State half = truth; half.x = shown.x; half.head = shown.head;
    gx::Frame p = frame(10, shown), c = frame(11, next); const gx::Frame r = frame(10, half);
    c.discontinuous = c.rollback_known = true; c.rollback_moved = 0x80; auto scene = correction(shown, half); scene->moved = 0x80; c.correction = scene;
    check(gx::rebase_previous(p, c), "a rollback that moved the camera is taken in");
    for (size_t i = 0; i < p.draws.size(); ++i)
      for (int k = 0; k < 24; ++k) check(std::abs(p.draws[i].posMatrices[k] - r.draws[i].posMatrices[k]) < 2e-3f, "a fighter that stayed is seen through the corrected camera"); }
  // A joint the corrected frame does not have: its draws pair with nothing (the item was never there), the rest is as above.
  { gx::Frame p = frame(10, shown), c = frame(11, next); c.discontinuous = c.rollback_known = true; c.rollback_moved = 0x81; c.correction = correction(shown, truth, 3);
    check(gx::rebase_previous(p, c), "a rollback that removed an object is taken in");
    check(p.draws[2].object_generation != c.draws[2].object_generation, "a draw the corrected frame does not have pairs with nothing");
    check(p.draws[1].object_generation == c.draws[1].object_generation, "the others still pair"); }
  // Not neighbours, a hard cut, no answer from the game: left as they were.
  { gx::Frame p = frame(9, shown), c = frame(11, next); c.discontinuous = c.rollback_known = true; c.correction = correction(shown, truth);
    check(!gx::rebase_previous(p, c) && c.discontinuous && !c.rebased, "a frame in between is missing: nothing is claimed"); }
  { gx::Frame p = frame(10, shown), c = frame(11, next); c.discontinuous = c.hard_cut = c.rollback_known = true; c.correction = correction(shown, truth);
    check(!gx::rebase_previous(p, c) && c.discontinuous, "a hard cut stays one"); }
  { gx::Frame p = frame(10, shown), c = frame(11, next); c.discontinuous = c.rollback_known = true;
    check(!gx::rebase_previous(p, c) && c.discontinuous, "no corrected frame, no change"); }
  // Broken payloads.
  { gx::CorrectedScene s; MuNativePoseSnapshot bad{}; bad.kind = MU_NATIVE_POSE_CORRECTED; bad.has_view = 1; bad.joint_count = 1;
    check(!gx::add_corrected_snapshot(bad, s), "joints without an array are refused");
    MuNativePoseJoint j{}; j.generation = 1; j.first_track = 5; bad.joints = &j;
    check(!gx::add_corrected_snapshot(bad, s), "a track range outside the snapshot is refused");
    bad.joint_count = 0; bad.view[3] = NAN;
    check(!gx::add_corrected_snapshot(bad, s), "a broken camera is refused"); }
  std::puts("rollback rebase passed");
}
