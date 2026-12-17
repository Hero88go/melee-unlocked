// The Static engine on Linux without the copy-and-patch RAM translator: the same rejecting
// stubs the Source engine ships in app/source_guest_boundary.cpp. try_translate_ram returning
// false makes ppc_runtime.cpp fall back to interpret(), which is the reference behavior — RAM
// code (Gecko C0/C2 injections, mod assembly) still runs, at interpreter speed. The x64 JIT
// is a separate later port: its stencil extraction (tools/extract_ppc_stencils.py) reads MSVC
// COFF objects today and would need to read ELF ones.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "ram_translator.h"
namespace host { [[noreturn]] void die(const char*, ...); }
namespace ppc {
bool try_translate_ram(Context&, uint8_t*, uint32_t) { return false; }
void configure_ram_translator(bool enabled) {
  if (enabled) host::die("the RAM translator is not in this build (Linux static engine)");
}
void reset_ram_translator() {}
RamTranslatorStats ram_translator_stats() { return {}; }
}
