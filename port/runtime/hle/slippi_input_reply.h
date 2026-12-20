// Shared game-facing Slippi 3.7.0 input reply for the desktop and iPhone hosts.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "slippi_net.h"
#include "slippi_input_suggestions.h"
#include <random>

namespace slippi::input_reply {
constexpr int kRxbRemotes = 3;
constexpr size_t fixed_size = 559;
static_assert(PAD_FULL_SIZE == suggestions::kReportBytes && ROLLBACK_MAX_FRAMES == suggestions::kPredictedFrames);

// Caller writes the frame result and player count first. Early inputs follow
// the base reply when enabled. Triple sessions instead reserve that extension.
inline void append(std::vector<uint8_t>& q, int32_t frame, uint8_t remote_count,
                   const std::unique_ptr<RemotePadOutput> (&results)[REMOTE_PLAYER_MAX],
                   uint32_t last_checksum_frame, uint32_t last_checksum, bool triples,
                   int32_t (&latest_read)[REMOTE_PLAYER_MAX]) {
  auto append_u32 = [](std::vector<uint8_t>& out, uint32_t value) {
    for (int i = 3; i >= 0; --i) out.push_back(uint8_t(value >> (8*i)));
  };
  remote_count = std::min<uint8_t>(remote_count, REMOTE_PLAYER_MAX);
  for (int i = 0; i < remote_count && i < kRxbRemotes; ++i) {
    if (!results[i]->is_disconnected) { append_u32(q, (uint32_t)results[i]->checksum_frame); append_u32(q, results[i]->checksum); continue; }
    // A dropped player's checksums stop: the game gets someone else's current one to compare. Their
    // frames need no such trick, FillDroppedPlayerInputs keeps them current.
    append_u32(q, last_checksum_frame); append_u32(q, last_checksum);
  }
  for (int i = remote_count; i < kRxbRemotes; ++i) { append_u32(q, 0); append_u32(q, 0); }
  int offset[REMOTE_PLAYER_MAX] = {};
  for (int i = 0; i < remote_count; ++i) {
    const int64_t ahead = int64_t(results[i]->latest_frame) - frame;
    offset[i] = int(std::clamp<int64_t>(ahead, 0, ROLLBACK_MAX_FRAMES)) * PAD_FULL_SIZE;
    int32_t latest = std::min(results[i]->latest_frame, frame);
    latest_read[i] = latest;
    if (i < kRxbRemotes) append_u32(q, (uint32_t)latest);
  }
  for (int i = remote_count; i < REMOTE_PLAYER_MAX; ++i) { latest_read[i] = frame; if (i < kRxbRemotes) append_u32(q, (uint32_t)frame); }
  append_u32(q, (uint32_t)*std::min_element(std::begin(latest_read), std::end(latest_read)));
  // Per remote: its pads (oldest frame last), what the game loads when it has none for the frame
  // (the latest), and the pads to predict each frame after its latest with: the latest input, or a
  // newer input suggestion from that player. The game checks every prediction against the real
  // input and rolls back if they differ.
  uint8_t latest_inputs[REMOTE_PLAYER_MAX][PAD_FULL_SIZE] = {};
  std::vector<uint8_t> pads[REMOTE_PLAYER_MAX];
  std::vector<uint8_t> predicted[REMOTE_PLAYER_MAX];
  for (int i = 0; i < REMOTE_PLAYER_MAX; ++i) {
    std::vector<uint8_t>& tx = pads[i];
    if (i < remote_count && offset[i] < (int)results[i]->data.size()) tx.assign(results[i]->data.begin() + offset[i], results[i]->data.end());
    tx.resize(PAD_FULL_SIZE * ROLLBACK_MAX_FRAMES, 0);
    std::copy(tx.begin(), tx.begin() + PAD_FULL_SIZE, latest_inputs[i]);
    uint8_t predictions[suggestions::kPredictedFrames][suggestions::kReportBytes];
    for (auto& p : predictions) std::memcpy(p, latest_inputs[i], PAD_FULL_SIZE);
    if (i < remote_count) suggestions::fill_predictions((size_t)i, latest_read[i], results[i]->is_disconnected, latest_inputs[i], predictions);
    predicted[i].assign(&predictions[0][0], &predictions[0][0] + sizeof predictions);
  }
  for (int i = 0; i < kRxbRemotes; ++i) q.insert(q.end(), pads[i].begin(), pads[i].end());
  // Slippi 3.7.0. The frame each remote player's fighter despawns on, 0 if it does not: the game
  // compares it with the frame it is processing, so it lands on the same frame for everyone, also in
  // a rollback.
  auto despawn = [&](int i) { return i < remote_count ? (uint32_t)results[i]->despawn_frame : 0u; };
  for (int i = 0; i < kRxbRemotes; ++i) append_u32(q, despawn(i));
  for (int i = 0; i < kRxbRemotes; ++i) q.insert(q.end(), predicted[i].begin(), predicted[i].end());
  // Random bits the game sends with its next pad and mixes into the RNG seed. Not from the match's
  // own generator: the opponent sees them and could work out that generator's state.
  { static std::random_device pad_rng_bits; q.push_back((uint8_t)(pad_rng_bits() & 0xFF)); }
  // Triples (5 or 6 players, Source Port only): the early block at its full size with no entries
  // (these matches take no early pads), then for remotes 4 and 5 their checksum pair, latest frame,
  // pads, despawn frame and predicted pads, as Slippi's reply above has them for remotes 1 to 3.
  if (triples) {
    q.insert(q.end(), (size_t)kRxbRemotes * (1 + host::early_input::kMaxEntries * (4 + PAD_FULL_SIZE)), 0);
    for (int i = kRxbRemotes; i < REMOTE_PLAYER_MAX; ++i) {
      if (i < remote_count && !results[i]->is_disconnected) { append_u32(q, (uint32_t)results[i]->checksum_frame); append_u32(q, results[i]->checksum); }
      else if (i < remote_count) { append_u32(q, last_checksum_frame); append_u32(q, last_checksum); }
      else { append_u32(q, 0); append_u32(q, 0); }
      append_u32(q, (uint32_t)latest_read[i]);
      q.insert(q.end(), pads[i].begin(), pads[i].end());
      append_u32(q, despawn(i));
      q.insert(q.end(), predicted[i].begin(), predicted[i].end());
    }
    return;
  }
 }
} // namespace slippi::input_reply
