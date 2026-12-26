// After an online rollback: the frame on screen, put on the timeline that really happened.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "authored_pose.h"
#include "../abi/mu_native_pose.h"
#include <cstdint>
#include <memory>
#include <vector>
namespace gx {
struct Frame;
// A rollback replaces frame N, which was shown, and hands over frame N+1 of the corrected timeline. The sub-frame solver
// draws a tick from its two frames, and the N it has is the mispredicted one: no step from it to N+1 ever happened. Until
// 12-26 the frame was therefore drawn apart: every bone of a fighter went on by an old step of its own (heads and
// shoulders came off the body), stage pieces held while the camera moved, and the upscaler's history was dropped.
//
// The game has simulated the right N again on the way to N+1, so it hands over that frame's camera and joints (each joint
// the shown picture used, by identity). rebase_previous puts them into N's draws, and the tick is then an ordinary one
// for every part of the picture: fighters, items, stage and camera alike. What differs from the N on screen is a real
// correction, and only that settles (SubFrameSolver::settles).
struct CorrectedScene {
  bool has_shown = false, has_true = false;
  std::array<float, 12> shown_view{}, true_view{};       // the match camera: as shown, and as it should have been
  uint32_t shown_quake = 0, true_quake = 0;
  std::array<float, 2> shown_shift{}, true_shift{};
  std::vector<MuNativePoseJoint> joints;                 // first_track indexes `tracks`, whose byte offsets index `bytes`
  std::vector<MuNativePoseTrack> tracks;
  std::vector<uint8_t> bytes;
  uint64_t shown_sequence = 0;                           // the frame on screen
  uint8_t moved = 0xFF;                                  // Frame::rollback_moved: a fighter it leaves out is as it was shown
  bool still(uint8_t owner) const { return owner < 6 && !(moved >> owner & 1); }
};
// Simulation thread: takes a MU_NATIVE_POSE_SHOWN_VIEW or _CORRECTED snapshot into `scene`; false for a malformed one.
bool add_corrected_snapshot(const MuNativePoseSnapshot& snapshot, CorrectedScene& scene);

struct RebaseStats {
  uint64_t frames = 0, unchanged = 0;                    // rollbacks taken in, and those where no joint or camera differed
  uint64_t prepared = 0;                                 // those whose joints were ready before their frame was
  uint64_t draws = 0, lost = 0;                          // draws moved to the corrected frame; draws it does not have
  double seconds = 0, worst = 0;
};
RebaseStats& rebase_stats();
// The game has the corrected frame before it goes on to the one that is shown next. Handing it over at once lets the
// presentation thread do most of the work while that frame is still being made: it then waits for almost none of it.
void hand_over_correction(std::shared_ptr<const CorrectedScene> scene);   // simulation thread
void prepare_rebase(const Frame& shown);                                  // presentation thread, between presents
// Presentation thread, before the two frames are paired. Uses up cur.correction; true when `cur` is now an ordinary
// neighbour of `prev` (cur.rebased set, cur.discontinuous cleared). False leaves both as they were.
bool rebase_previous(Frame& prev, Frame& cur);
}  // namespace gx
