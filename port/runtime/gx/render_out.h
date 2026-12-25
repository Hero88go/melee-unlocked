// Render to a file: --render-out <path> writes the presented picture of every replay frame inside
// the clip (--replay-start / --replay-end, default the whole replay) as raw yuv420p (--render-format bgra: BGRA, 4 bytes a pixel), top row first,
// --render-size WxH, to a file or a named pipe (an encoder reads it), and --audio-dump then holds
// the same frames' sound. Nothing is shown and no swap is waited on, so a hidden --fast run renders
// as fast as the machine allows.
//
// The replay viewer's gate (host/replay_control.cpp) says which frames are inside the clip; the
// renderer and the audio dump read it here. Header only, so every target that compiles the renderer
// has it without the replay player.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <cstdint>

namespace gx::render_out {
inline std::atomic<bool> enabled{false};    // --render-out was given
inline std::atomic<bool> emitting{false};   // the frame being simulated is inside the clip
inline std::atomic<uint64_t> frames{0};     // replay frames inside the clip so far (this one included)
inline std::atomic<bool> finished{false};   // the clip's last frame was simulated
// --replay-after-end N: after the replay's last frame the match scene still runs (the GAME! call and
// its freeze) until it exits by itself. Up to N of those frames are written too, one per picture shown.
inline std::atomic<int32_t> tail_frames{0};   // asked for
inline std::atomic<bool> tail{false};         // the replay's last frame was simulated and the clip reaches it
// The replay viewer's: called by the renderer once the tail asked for is written (the game then exits).
inline std::atomic<void (*)()> tail_done{nullptr};
// The renderer's: returns once every picture so far is in the file. Called before the game exits.
inline std::atomic<void (*)()> drain{nullptr};
}  // namespace gx::render_out
