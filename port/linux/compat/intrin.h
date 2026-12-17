// Linux stand-in for MSVC's intrin.h, as the generated guest translation includes it: only
// _rotl is used (about 28k sites across port/generated). GCC's ia32intrin.h already provides
// _rotl as a macro once immintrin.h is in scope, as it is through ppc.h ahead of this header
// in every generated unit, so the inline fallback below is for a toolchain without it. Both
// forms are the exact x86 rotate; the choice between them cannot affect determinism.
#pragma once
#include <cstdint>
#ifndef _rotl
static inline uint32_t _rotl(uint32_t value, int shift) {
  const int s = shift & 31;
  return s ? (value << s) | (value >> (32 - s)) : value;
}
#endif
