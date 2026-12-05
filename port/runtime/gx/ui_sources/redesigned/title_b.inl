// Start screen B, "Classic" (the approved design, title audit section 6, with the round 3 shared kit):
// the calm one. A centred 320u flat wordmark whose letters rise in, no streaks and no light on the
// word; the plate's sheen is its only idle motion. Its payoff inside the 80 ms hold: the word's first
// shadow turns signal (the kit's flat word does this on the press). Original clean-room code.
// SPDX-License-Identifier: GPL-2.0-or-later
// Included by menus.inl inside namespace gx::redesigned::menus.

namespace title::b {

inline LockupSpec lockup(bool narrow) { return lockup_centre(narrow); }

inline const ScreenDef& def() {
  static const ScreenDef d = [] {
    ScreenDef s;
    s.id = Screen::B;
    s.lockup = &lockup;
    return s;
  }();
  return d;
}

}  // namespace title::b
