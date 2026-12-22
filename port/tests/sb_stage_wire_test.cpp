// Stage Builder custom stage transfer: the wire format (port/runtime/hle/sb_stage_wire.h).
#include "sb_stage_wire.h"
#include <cstdio>
#include <cstdlib>

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

int main() {
  const uint8_t key[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  sb_stage::Message m;

  // A request and a refusal carry just the key.
  auto req = sb_stage::encode(sb_stage::kRequest, key);
  CHECK(req.size() == sb_stage::kHeader);
  CHECK(sb_stage::decode(req.data(), req.size(), &m) && m.kind == sb_stage::kRequest && m.key[7] == 8 && m.bytes.empty());
  auto none = sb_stage::encode(sb_stage::kNone, key);
  CHECK(sb_stage::decode(none.data(), none.size(), &m) && m.kind == sb_stage::kNone);

  // The stage itself round-trips.
  std::vector<uint8_t> json(1000, 'x');
  auto data = sb_stage::encode(sb_stage::kData, key, json.data(), json.size());
  CHECK(sb_stage::decode(data.data(), data.size(), &m) && m.kind == sb_stage::kData && m.bytes == json);

  // Malformed: short, wrong magic or version, unknown kind, trailing bytes, length that lies, empty or too big.
  CHECK(!sb_stage::decode(data.data(), 3, &m));
  auto bad = data; bad[0] = 'X'; CHECK(!sb_stage::decode(bad.data(), bad.size(), &m));
  bad = data; bad[2] = 2; CHECK(!sb_stage::decode(bad.data(), bad.size(), &m));
  bad = req; bad[3] = 9; CHECK(!sb_stage::decode(bad.data(), bad.size(), &m));
  bad = req; bad.push_back(0); CHECK(!sb_stage::decode(bad.data(), bad.size(), &m));
  bad = data; bad.pop_back(); CHECK(!sb_stage::decode(bad.data(), bad.size(), &m));
  bad = data; bad[sb_stage::kHeader + 3] ^= 1; CHECK(!sb_stage::decode(bad.data(), bad.size(), &m));
  auto empty = sb_stage::encode(sb_stage::kData, key, json.data(), 0);
  CHECK(!sb_stage::decode(empty.data(), empty.size(), &m));
  std::vector<uint8_t> big(sb_stage::kMaxBytes + 1, 'y');
  auto huge = sb_stage::encode(sb_stage::kData, key, big.data(), big.size());
  CHECK(!sb_stage::decode(huge.data(), huge.size(), &m));
  big.pop_back();
  auto max = sb_stage::encode(sb_stage::kData, key, big.data(), big.size());
  CHECK(sb_stage::decode(max.data(), max.size(), &m) && m.bytes.size() == sb_stage::kMaxBytes);

  // Random bytes never crash and never decode as something too big.
  std::srand(1);
  for (int i = 0; i < 20000; ++i) {
    std::vector<uint8_t> r((size_t)(std::rand() % 64));
    for (auto& b : r) b = (uint8_t)std::rand();
    if (r.size() > 3 && std::rand() % 2) { r[0] = 'S'; r[1] = 'B'; r[2] = sb_stage::kVersion; }
    if (sb_stage::decode(r.data(), r.size(), &m)) CHECK(m.bytes.size() <= sb_stage::kMaxBytes);
  }

  // A peer's messages: at most kMaxPerSecond a second, and the offer sent to it once.
  {
    sb_stage::PeerGuard g;
    for (uint32_t i = 0; i < sb_stage::kMaxPerSecond; ++i) CHECK(g.allow(5000));
    CHECK(!g.allow(5000));
    CHECK(!g.allow(5999));          // the same second: still dropped
    CHECK(g.allow(6000));           // a new second
    CHECK(g.send_offer());          // the first request gets the stage
    CHECK(!g.send_offer());         // a second one does not
    g.answered = false;             // the game offered again (SetSbStageOffer)
    CHECK(g.send_offer());
    // A flood of requests in one match costs one stage upload, whatever the rate.
    sb_stage::PeerGuard f;
    int sent = 0;
    for (uint64_t t = 0; t < 60000; t += 10) if (f.allow(t) && f.send_offer()) ++sent;
    CHECK(sent == 1);
  }

  {
    // "Enable Custom Stages": only "1" turns downloads on (slippi_online.cpp sb_downloads_on).
    CHECK(!sb_stage::downloads_on(nullptr));
    CHECK(!sb_stage::downloads_on(""));
    CHECK(!sb_stage::downloads_on("0"));
    CHECK(!sb_stage::downloads_on("10"));
    CHECK(!sb_stage::downloads_on("true"));
    CHECK(sb_stage::downloads_on("1"));
  }

  // The agreement's messages carry just the key; anything longer is refused.
  for (uint8_t kind = sb_stage::kPropose; kind <= sb_stage::kPlain; ++kind) {
    auto msg = sb_stage::encode(kind, key);
    CHECK(msg.size() == sb_stage::kHeader);
    CHECK(sb_stage::decode(msg.data(), msg.size(), &m) && m.kind == kind && m.bytes.empty());
    msg.push_back(0);
    CHECK(!sb_stage::decode(msg.data(), msg.size(), &m));
  }

  // The agreement with several peers (a Friends room of four: this game and three peers).
  {
    auto msg = [&](uint8_t kind, const uint8_t* k) {
      sb_stage::Message out;
      auto bytes = sb_stage::encode(kind, k);
      CHECK(sb_stage::decode(bytes.data(), bytes.size(), &out));
      return out;
    };
    const uint8_t other[8] = {9, 9, 9, 9, 9, 9, 9, 9};
    sb_stage::Agreement a;
    uint8_t heard[8] = {};
    int answered = 0, have = 0, missing = 0;
    CHECK(a.proposal(3, heard) < 0);

    // Peer 1 (port 2) proposes; peer 0 (port 3) proposes another stage: the lower port's proposal is the one heard.
    CHECK(a.receive(1, 2, msg(sb_stage::kPropose, key)));
    CHECK(a.receive(0, 3, msg(sb_stage::kPropose, other)));
    CHECK(a.proposal(3, heard) == 1 && heard[0] == 1);
    // Only the first `count` peers count (a peer index past the match's players is never read).
    CHECK(a.proposal(1, heard) == 0 && heard[0] == 9);

    // Asking for the stage is a sign of life, not an answer of HAVE or MISSING.
    CHECK(!a.receive(0, 3, msg(sb_stage::kRequest, key)));
    a.tally(3, key, &answered, &have, &missing);
    CHECK(answered == 1 && have == 0 && missing == 0);
    CHECK(a.receive(0, 3, msg(sb_stage::kHave, key)));
    CHECK(!a.receive(0, 3, msg(sb_stage::kRequest, key)));   // a late request never takes back HAVE
    CHECK(a.receive(2, 4, msg(sb_stage::kMissing, key)));
    a.tally(3, key, &answered, &have, &missing);
    CHECK(answered == 2 && have == 1 && missing == 1);
    // Answers about another key are not counted for this one.
    a.tally(3, other, &answered, &have, &missing);
    CHECK(answered == 0 && have == 0 && missing == 0);

    // A decision is read from the proposer's port, for that key only.
    CHECK(a.decision(3, 2, key) == 0);
    CHECK(a.receive(1, 2, msg(sb_stage::kPlain, key)));
    CHECK(a.decision(3, 2, key) == sb_stage::kPlain);
    CHECK(a.decision(3, 2, other) == 0);
    CHECK(a.decision(3, 3, key) == 0);   // another port's decision is not the proposer's
    CHECK(a.receive(1, 2, msg(sb_stage::kPlay, key)));
    CHECK(a.decision(3, 2, key) == sb_stage::kPlay);

    // A data, refusal or out-of-range peer is not about the agreement.
    CHECK(!a.receive(0, 3, msg(sb_stage::kNone, key)));
    CHECK(!a.receive(sb_stage::kPeersMax, 6, msg(sb_stage::kPropose, key)));
    CHECK(!a.receive(-1, 6, msg(sb_stage::kPropose, key)));

    // After a match everything is forgotten.
    a.reset();
    CHECK(a.proposal(3, heard) < 0);
    a.tally(3, key, &answered, &have, &missing);
    CHECK(answered == 0 && a.decision(3, 2, key) == 0);
  }

  if (failures) return 1;
  std::printf("sb stage wire: ok\n");
  return 0;
}
