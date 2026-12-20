// SPDX-License-Identifier: GPL-2.0-or-later
// Retail iPhone Direct supports native inputs and platform labels. Desktop
// extensions, voice and alternate controls are unavailable in this client.
#include "slippi_online.h"
#include "voice.h"
#include "mu_plugin.h"
#include "controls.h"
#include "gecko_session.h"
#include "early_input.h"
#include "yougame_link.h"
#include "lcancel.h"
#include "chat.h"
#include "replay_bar.h"
#include "gx_core.h"
#include <cstdio>
#include <cstdarg>

namespace screen_label { void show(const char*, double) {} }
namespace gecko_session { std::vector<uint8_t> lock_message() { return {}; } }
#ifdef MU_STANDALONE_PEER
namespace gx { uint32_t shield_color_online() { return 0; } }
#endif
namespace chat { bool offered() { return false; } }
namespace host {
#ifdef MU_STANDALONE_PEER
void log(const char* msg, ...) {
  va_list args;
  va_start(args, msg);
  vfprintf(stderr, msg, args);
  va_end(args);
  fputc('\n', stderr);
}
#endif
namespace early_input { void note_received() {} }
namespace voice {
bool big_frames() { return false; }
void session_end(const void*) {}
void set_voice_on(int, bool) {}
void session_begin(const void*, int, Sink) {}
void set_big_frames(bool) {}
void replay::record(int, uint16_t, uint8_t, const uint8_t*, size_t, bool) {}
void receive(int, uint16_t, uint8_t, const uint8_t*, size_t) {}
Settings settings() { return {}; }
}
}
namespace slippi::online {
const LocalBuild& local_build() { static const LocalBuild build{}; return build; }
bool early_inputs_accept() { return false; }
std::string ranked_rules_digest(int) { return {}; }
int session_mode_or_parked() { return 2; }
Config& config() { static Config cfg; return cfg; }
}
namespace lcancel { bool automatic_active_online() { return false; } }
namespace yougame { bool session() { return false; } }
namespace controls {
std::vector<std::vector<uint8_t>> before_selection(bool) { return {}; }
bool engine_supported() { return false; }
bool advertise() { return false; }
}
namespace mu_plugin {
void room_message(int, uint8_t, const uint8_t*, size_t) {}
const MuPlugin* media() { return nullptr; }
}

