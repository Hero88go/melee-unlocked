// Native Slippi savestates for the statically linked MU image.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "Rollback.h"
#include "static_game.h"
#include "host_services.h"
#include "native_savestate.h"
#include "native_slippi_bridge.h"
#include "slippi_net.h"
#include "gx_core.h"
#include <exception>

namespace mu_rollback {
namespace {
native_savestate::Engine states;

bool begin() {
    const auto& game = linux_host::game_api();
    const auto& sections = linux_host::writable_image_regions();
    if (!game.snapshot_ranges || !game.state_exclusions || !mu_ios_memory_base ||
        sections.size()!=2 || game.snapshot_ranges(nullptr,0)!=3) return false;
    std::vector<MuStateRegion> regions(3);
    if (game.snapshot_ranges(regions.data(),3)!=3) return false;
    // The only destinations are MEM1 and the game's own .data/.bss. Neither
    // the wire nor a replay can supply pointers, offsets or snapshot bytes.
    if (uintptr_t(regions[0].address)!=mu_ios_memory_base ||
        regions[0].size!=linux_host::mem1_bytes) return false;
    for (size_t i=0;i<sections.size();++i)
        if (regions[i+1].address!=sections[i].address || regions[i+1].size!=sections[i].size)
            return false;
    const uint32_t count=game.state_exclusions(nullptr,0);
    if (!count || count>65536) return false;
    std::vector<MuStateRegion> exclusions(count);
    if (game.state_exclusions(exclusions.data(),count)!=count) return false;
    // Same sound and reporting exclusions as Mac MU, relative to each
    // statically linked section instead of a desktop shared library.
    struct Exclusion { bool bss; uint32_t offset, size; };
    static constexpr Exclusion sound[] = {
#include "ios_sound_ranges.h"
    };
    for (const auto& item:sound) {
        const auto& section=sections[item.bss?1:0];
        if (uint64_t(item.offset)+item.size>section.size) return false;
        exclusions.push_back({static_cast<uint8_t*>(section.address)+item.offset,item.size});
    }
    auto spans=native_savestate::subtract(regions,exclusions);
    if (spans.empty()) return false;
    states.begin(std::move(spans),slippi::ROLLBACK_MAX_FRAMES);
    linux_host::log("Slippi snapshots: %zu bytes, %zu exclusions, %d slots",
                    states.bytes(),exclusions.size(),slippi::ROLLBACK_MAX_FRAMES);
    return states.active();
}
}

void reset() { states.end(); }

int32_t command(uint8_t cmd, const uint8_t *payload, uint32_t length, uint8_t*, uint32_t,
                uint32_t *size) {
    using namespace slippi::online;
    if (size) *size=0;
    if (cmd==CMD_CLEANUP_CONNECTION) reset();
    if (cmd!=CMD_CAPTURE_SAVESTATE && cmd!=CMD_LOAD_SAVESTATE) return NATIVE_COMMAND_UNKNOWN;
    // Native MU explicitly excludes host state. Never follow a preserve list.
    if (!size || !command_payload_valid(cmd,payload,length) ||
        (cmd==CMD_LOAD_SAVESTATE && bridge_detail::be32(payload+4)!=0))
        return NATIVE_COMMAND_BOUNDS;
    const int32_t frame=int32_t(bridge_detail::be32(payload));
    try {
        if (cmd==CMD_CAPTURE_SAVESTATE) {
            if (!states.active() && !begin()) return NATIVE_COMMAND_NEEDS_NATIVE_ROLLBACK;
            states.capture(frame);
            return states.has(frame) ? NATIVE_COMMAND_OK : NATIVE_COMMAND_NEEDS_NATIVE_ROLLBACK;
        }
        if (!states.active() || !states.has(frame))
            return NATIVE_COMMAND_NEEDS_NATIVE_ROLLBACK;
#ifdef MU_TEST_FORCED_REWINDS
        // Diagnostic rewinds revisit confirmed frames even after a real
        // prediction correction. Retain older checkpoints for that test.
        if (!states.load_keep(frame))
#else
        if (!states.load(frame))
#endif
            return NATIVE_COMMAND_NEEDS_NATIVE_ROLLBACK;
        gx::mark_discontinuity(true);
        return NATIVE_COMMAND_OK;
    } catch (const std::exception& e) {
        linux_host::log("Slippi snapshot failure: %s",e.what());
        reset();
        return NATIVE_COMMAND_NEEDS_NATIVE_ROLLBACK;
    }
}
}
