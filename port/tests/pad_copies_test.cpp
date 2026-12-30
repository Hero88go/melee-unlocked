// The rule for sending input packets more than once (runtime/abi/mu_pad_copies.h), and what it leaves of a lossy line.
#include "../runtime/abi/mu_pad_copies.h"

#include <cstdio>
#include <cstdlib>
#include <random>

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

struct Line { int late, extra; };
// `frames` packets over a line that loses `loss` of them; the sender only knows what the acks (also lost) tell it.
static Line run(double loss, int frames, unsigned seed) {
  std::mt19937 rng(seed); std::uniform_real_distribution<double> u(0, 1);
  MuPadCopies c; mu_pad_copies_start(&c); Line out{0, 0};
  for (int f = 0; f < frames; ++f) {
    const int copies = mu_pad_copies_packet(&c); out.extra += copies;
    int came = -1;
    for (int k = 0; k <= copies && came < 0; ++k) if (u(rng) >= loss) came = k;
    if (came < 0) ++out.late;
    if (came != 0 || u(rng) < loss) mu_pad_copies_lost(&c);   // nothing came, only a copy did, or the ack was lost
  }
  return out;
}

int main() {
  MuPadCopies c; mu_pad_copies_start(&c);
  // A clean line: on at the start, then nothing more for good.
  for (int i = 1; i < MU_PAD_COPY_START; ++i) CHECK(mu_pad_copies_packet(&c) == MU_PAD_COPY_MAX);
  for (int i = 0; i < 100000; ++i) CHECK(mu_pad_copies_packet(&c) == 0);
  // A loss turns them on, each time one follows after they went off for twice as long, never past the limit.
  uint32_t hold = MU_PAD_COPY_HOLD;
  for (int round = 0; round < 6; ++round) {
    mu_pad_copies_lost(&c);
    hold = hold * 2 > MU_PAD_COPY_HOLD_MAX ? MU_PAD_COPY_HOLD_MAX : hold * 2;
    uint32_t on = 0; while (mu_pad_copies_packet(&c)) ++on;
    CHECK(on == hold - 1);
  }
  // The packet counter wraps after 800 days; the rule goes on.
  mu_pad_copies_start(&c); c.sent = 0xFFFFFFF0u; c.off_at = c.sent + 100;
  int on = 0; while (mu_pad_copies_packet(&c)) ++on;
  CHECK(on == 99);
  // A game's first frames never count as lost.
  mu_pad_copies_start(&c); for (int i = 0; i < 100; ++i) { mu_pad_copies_packet(&c); mu_pad_copies_lost(&c); }
  CHECK(c.off_at == MU_PAD_COPY_START);
  // Marks: a whole number of pads is a first packet whatever its last byte is.
  CHECK(mu_pad_copy_number(0, 0xC1) == 0 && mu_pad_copy_number(1, 0xC1) == 1 && mu_pad_copy_number(1, 0xC2) == 2);
  CHECK(mu_pad_copy_number(1, 0xC0) == 0 && mu_pad_copy_number(1, 0xC4) == 0 && mu_pad_copy_number(2, 0xC1) == 0);
  // An 8 minute match (28,800 frames), 20 of them.
  int late1 = 0, late3 = 0, clean = 0;
  for (unsigned s = 1; s <= 20; ++s) { late1 += run(0.002, 28800, s).late; late3 += run(0.03, 28800, s).late; clean += run(0, 28800, s).extra; }
  std::printf("0.2 %% lost: %d of 576000 late (1152 without copies); 3 %%: %d (17280 without); clean: %d extra packets a match\n", late1, late3, clean / 20);
  CHECK(late1 <= 60 && late3 <= 60 && clean / 20 <= MU_PAD_COPY_MAX * MU_PAD_COPY_START);
  std::puts("ok");
  return 0;
}
