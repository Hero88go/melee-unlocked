// Regression for the launcher's USB publisher and the host's actual adapter decoder.
// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>
#include "orca_bridge.h"
#include <cassert>

struct Pad {
  uint16_t button;
  int8_t stick_x, stick_y, sub_x, sub_y;
  uint8_t trig_l, trig_r;
};

int main() {
  using namespace yougame::pad_mirror;
  orca::Mirror m;
  m.create();
  Reader reader;
  assert(reader.attach({m.reader, sizeof(PadMirror)}));
  Pad pads[4]{};
  Origin origins[4]{};
  uint8_t raw[37]{0x21, 0x10, 0, 0, 127, 127, 127, 127};
  auto poll = [&] {
    orca::publish(*m.view, raw, 500);
    uint8_t copy[37]{};
    assert(reader.read(copy));
    return decode(copy, origins, pads);
  };
  assert(poll()==1 && pads[0].button==0);
  raw[2]=1; raw[3]=1; // A and Start
  raw[4]=207; raw[7]=47; raw[8]=135;
  assert(poll()==1 && pads[0].button==0x1100);
  assert(pads[0].stick_x==80 && pads[0].sub_y==-80 && pads[0].trig_l==135);
  raw[2]=raw[3]=0;
  assert(poll()==1 && pads[0].button==0);
  raw[1]=0;
  assert(poll()==0);
  uint8_t copy[37]{};
  assert(!reader.read(copy, Reader::Clock::now()+std::chrono::seconds(1)));
  puts("Orca mirror: A, Start, analog axes, trigger, release, disconnect and stale reports passed");
}
