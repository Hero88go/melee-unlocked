// Stage Builder custom stage transfer between two Melee Unlocked games (NP_MSG_MU_SB_STAGE, slippi_net.h).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A game that picked a custom stage for an online match gives its host the stage's stage.json (the game's
// sb_online.c, through MU_SB_STAGE_COMMAND). A game that does not have that stage asks its peers for it by the first
// 8 bytes of the stage's hash; a peer's host answers from what its game offered, or with "none". Only stage.json
// travels (at most kMaxBytes): no file names, no paths, no other files. The receiving game checks the hash and
// parses the stage before it writes anything, always to a path it makes itself.
//
// Wire (after the message id): 'S' 'B' version kind key[8], then for kData: u32 length (big-endian) and the bytes.
//
// With more than one opponent (a Friends room of 3 to 6, or a matchmade Doubles match), the games also agree over
// this channel instead of quick chat: the player who picked a custom stage sends kPropose; every other game answers
// kHave or kMissing once it has looked for the stage (and downloaded it, if it may); the proposer then sends kPlay, only when every peer answered
// kHave, else kPlain. Every game plays the custom stage only on the proposer's kPlay, so one player without the stage
// means the plain host stage for all (Agreement, below). Each of these carries just the key.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace sb_stage {

constexpr uint8_t kVersion = 1;
constexpr uint8_t kRequest = 1;   // "send me the stage with this key"
constexpr uint8_t kData = 2;      // the stage
constexpr uint8_t kNone = 3;      // "I have no stage with this key"
constexpr uint8_t kPropose = 4;   // "let's play the stage with this key" (the player who picked it)
constexpr uint8_t kHave = 5;      // "I have it and can play it"
constexpr uint8_t kMissing = 6;   // "I don't have it"
constexpr uint8_t kPlay = 7;      // the proposer: everyone has it, play it
constexpr uint8_t kPlain = 8;     // the proposer: play the plain host stage
constexpr size_t kKeyBytes = 8;
constexpr size_t kMaxBytes = 32000;   // the game's SB_IMPORT_MAX_JSON
constexpr size_t kHeader = 4 + kKeyBytes;

// The game's side (slippi_command, private to Melee Unlocked: C0-C9, D0-DF, E1-FE are taken; 0xDA, used here up to
// v0.7.10, is the character select frame since 1.0.65 and source_host.cpp answered our reads with it). First payload
// byte: kOp*. A host without it answers "unknown command", which the game reads as "no transfer here".
constexpr uint8_t kCommand = 0xCD;
constexpr uint8_t kOpProbe = 0;       // reply: kVersion
constexpr uint8_t kOpOfferBegin = 1;  // key[8] total u32 (0: offer nothing)
constexpr uint8_t kOpOfferPart = 2;   // offset u32, bytes (at most kChunk); the offer stands once all arrived
constexpr uint8_t kOpFetch = 3;       // key[8]; reply: 0 asked, 3 no peer takes them, kFetchOff downloads are off
constexpr uint8_t kOpStatus = 4;      // reply: state (0 waiting, 1 here, 2 refused, 3 nobody), total u32
constexpr uint8_t kOpRead = 5;        // offset u32; reply: up to kChunk bytes
constexpr size_t kChunk = 1024;
// kOpFetch's reply when the player has "Enable Custom Stages" on Disable in the launcher (MELEE_SB_DOWNLOADS): nothing is asked.
constexpr uint8_t kFetchOff = 4;
// "Enable Custom Stages": MELEE_SB_DOWNLOADS (online matches; or --sb-downloads) and MELEE_SB_REPLAYS (the stage a replay
// carries; or --sb-replays) are on only when exactly "1", as both launchers set them.
// Missing, empty or anything else is off, so a stage is never downloaded by mistake.
inline bool downloads_on(const char* env) { return env && env[0] == '1' && env[1] == 0; }
// The agreement with several peers (kPropose..kPlain above):
constexpr uint8_t kOpPeers = 6;   // reply: other games, those whose build takes these messages, this game's port,
                                  // the match kind (0 other, 1 a Friends lobby match, 2 a YouGame Doubles match)
constexpr uint8_t kOpSay = 7;     // kind key[8] (kind kPropose..kPlain): sent to every peer that takes them
constexpr uint8_t kOpHeard = 8;   // reply: 1 port key[8] for the lowest port's proposal, else 0
constexpr uint8_t kOpTally = 9;   // key[8] port; reply: answered, have, missing, port's decision (0 none, 1 play, 2 plain)
constexpr uint8_t kOpReset = 10;  // forget what peers proposed, answered and decided (a match ended, a stage select)

struct Message {
  uint8_t kind = 0;
  uint8_t key[kKeyBytes] = {};
  std::vector<uint8_t> bytes;   // kData only
};

inline std::vector<uint8_t> encode(uint8_t kind, const uint8_t key[kKeyBytes], const uint8_t* bytes = nullptr,
                                   size_t size = 0) {
  std::vector<uint8_t> out = {'S', 'B', kVersion, kind};
  out.insert(out.end(), key, key + kKeyBytes);
  if (kind == kData) {
    out.push_back((uint8_t)(size >> 24));
    out.push_back((uint8_t)(size >> 16));
    out.push_back((uint8_t)(size >> 8));
    out.push_back((uint8_t)size);
    out.insert(out.end(), bytes, bytes + size);
  }
  return out;
}

// False for anything malformed: another version, an unknown kind, a length that does not match, too big.
inline bool decode(const uint8_t* p, size_t n, Message* m) {
  if (!p || !m || n < kHeader || p[0] != 'S' || p[1] != 'B' || p[2] != kVersion) return false;
  m->kind = p[3];
  std::memcpy(m->key, p + 4, kKeyBytes);
  m->bytes.clear();
  if (m->kind == kRequest || m->kind == kNone || (m->kind >= kPropose && m->kind <= kPlain)) return n == kHeader;
  if (m->kind != kData || n < kHeader + 4) return false;
  const size_t len = (size_t)p[kHeader] << 24 | (size_t)p[kHeader + 1] << 16 | (size_t)p[kHeader + 2] << 8 |
                     p[kHeader + 3];
  if (len == 0 || len > kMaxBytes || n != kHeader + 4 + len) return false;
  m->bytes.assign(p + kHeader + 4, p + n);
  return true;
}

// The host's side of the game command (slippi_online.cpp): the game's offer as it arrives in parts, and reads of
// the stage that arrived. Pure, so tests/fuzzing reach the same code the host runs.
struct Offer {
  uint8_t key[kKeyBytes] = {};
  uint32_t total = 0;          // announced size; 0 = no offer
  std::vector<uint8_t> bytes;  // complete once bytes.size() == total

  // kOpOfferBegin payload (after the op byte): key[8] total u32. False if malformed. A size over kMaxBytes offers
  // nothing.
  bool begin(const uint8_t* p, size_t n) {
    if (!p || n != kKeyBytes + 4) return false;
    std::memcpy(key, p, kKeyBytes);
    total = (uint32_t)p[kKeyBytes] << 24 | (uint32_t)p[kKeyBytes + 1] << 16 | (uint32_t)p[kKeyBytes + 2] << 8 |
            p[kKeyBytes + 3];
    bytes.clear();
    if (total > kMaxBytes) total = 0;
    return true;
  }
  // kOpOfferPart payload: offset u32, then at most kChunk bytes, in order and within the announced size.
  bool part(const uint8_t* p, size_t n) {
    if (!p || n < 5 || n > 4 + kChunk || !total) return false;
    const uint32_t at = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    const size_t len = n - 4;
    if (at != bytes.size() || (size_t)at + len > total) return false;
    bytes.insert(bytes.end(), p + 4, p + n);
    return true;
  }
  bool complete() const { return total != 0 && bytes.size() == total; }
};

// A peer's messages, so a peer cannot make this game upload its stage over and over (a 12-byte request costs this
// game up to kMaxBytes on the reliable channel). A game asks once per match (RequestSbStage), so:
//  - at most kMaxPerSecond messages a second from one peer, the rest dropped before they are even decoded;
//  - the offer is sent to each peer at most once (until the game offers again), later requests get kNone.
constexpr uint32_t kMaxPerSecond = 4;
struct PeerGuard {
  uint64_t window_ms = 0;   // start of the current second
  uint32_t count = 0;       // messages in it
  bool answered = false;    // the offer already went to this peer
  bool warned = false;      // dropped messages logged once

  // False when this message is over the rate (drop it).
  bool allow(uint64_t now_ms) {
    if (count == 0 || now_ms - window_ms >= 1000) { window_ms = now_ms; count = 0; }
    return ++count <= kMaxPerSecond;
  }
  // True the first time a request for the offer is answered with it; false after (answer kNone).
  bool send_offer() {
    if (answered) return false;
    answered = true;
    return true;
  }
};

// What the peers said about playing a custom stage this match (kPropose..kPlain, and kRequest as a sign of life),
// by peer index (the netplay client's remote index) with each peer's port. Pure, so tests reach what the host runs.
constexpr int kPeersMax = 5;
struct Agreement {
  struct Peer {
    int port = -1;
    bool proposed = false;
    uint8_t proposal[kKeyBytes] = {};
    uint8_t answer = 0;              // kHave, kMissing or kRequest (still looking), for answer_key
    uint8_t answer_key[kKeyBytes] = {};
    uint8_t decision = 0;            // kPlay or kPlain, for decision_key
    uint8_t decision_key[kKeyBytes] = {};
  };
  Peer peers[kPeersMax];

  void reset() { for (auto& p : peers) p = Peer{}; }

  // A decoded message from peer `idx` at `port`. False when it is not about the agreement (or idx is out of range).
  bool receive(int idx, int port, const Message& m) {
    if (idx < 0 || idx >= kPeersMax) return false;
    Peer& p = peers[idx];
    p.port = port;
    switch (m.kind) {
      case kPropose:
        p.proposed = true;
        std::memcpy(p.proposal, m.key, kKeyBytes);
        return true;
      case kRequest:
        // Asking for the stage means "still looking": it never replaces a final answer for that key.
        if (p.answer != 0 && std::memcmp(p.answer_key, m.key, kKeyBytes) == 0) return false;
        p.answer = kRequest;
        std::memcpy(p.answer_key, m.key, kKeyBytes);
        return false;   // also handled as a request
      case kHave:
      case kMissing:
        p.answer = m.kind;
        std::memcpy(p.answer_key, m.key, kKeyBytes);
        return true;
      case kPlay:
      case kPlain:
        p.decision = m.kind;
        std::memcpy(p.decision_key, m.key, kKeyBytes);
        return true;
      default:
        return false;
    }
  }

  // The proposal of the lowest port among the first `count` peers: its index, or -1 with none.
  int proposal(int count, uint8_t key[kKeyBytes]) const {
    int best = -1;
    for (int i = 0; i < count && i < kPeersMax; ++i)
      if (peers[i].proposed && (best < 0 || peers[i].port < peers[best].port)) best = i;
    if (best >= 0) std::memcpy(key, peers[best].proposal, kKeyBytes);
    return best;
  }

  // For a proposal with `key`: how many of the first `count` peers answered at all (kRequest included), have it,
  // and do not.
  void tally(int count, const uint8_t key[kKeyBytes], int* answered, int* have, int* missing) const {
    *answered = *have = *missing = 0;
    for (int i = 0; i < count && i < kPeersMax; ++i) {
      const Peer& p = peers[i];
      if (p.answer == 0 || std::memcmp(p.answer_key, key, kKeyBytes) != 0) continue;
      ++*answered;
      if (p.answer == kHave) ++*have;
      if (p.answer == kMissing) ++*missing;
    }
  }

  // What the peer at `port` decided for `key`: kPlay, kPlain, or 0 not yet.
  uint8_t decision(int count, int port, const uint8_t key[kKeyBytes]) const {
    for (int i = 0; i < count && i < kPeersMax; ++i)
      if (peers[i].port == port && peers[i].decision != 0 && std::memcmp(peers[i].decision_key, key, kKeyBytes) == 0)
        return peers[i].decision;
    return 0;
  }
};

// kOpRead payload: offset u32. Up to kChunk bytes of got from there into out; false past the end or malformed.
inline bool read_chunk(const std::vector<uint8_t>& got, const uint8_t* p, size_t n, std::vector<uint8_t>& out) {
  if (!p || n != 4) return false;
  const uint32_t at = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
  if (at > got.size()) return false;
  const size_t len = got.size() - at < kChunk ? got.size() - at : kChunk;
  out.assign(got.begin() + at, got.begin() + at + len);
  return true;
}

}  // namespace sb_stage
