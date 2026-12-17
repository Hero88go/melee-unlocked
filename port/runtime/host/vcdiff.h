// RFC 3284 VCDIFF decoder: standard code table, DJW and LZMA2/xz secondary compression (the two
// encodings xdelta3 produces), window by window so neither side is held whole in memory. Used for
// the Slippi GameFiles "*.diff" patches and for building the mod artwork discs in process.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace host {
// Returns false (with a message in `error`) on malformed input.
bool vcdiff_decode(const uint8_t* source, size_t source_size, const uint8_t* delta, size_t delta_size,
                   std::vector<uint8_t>& target, std::string* error = nullptr);

// The same decode with the source read on demand and each window's target bytes handed to
// write_target in order, so neither the source nor the target is held whole in memory (disc-sized
// patches). COPY addresses stay inside their own window, so earlier output is never needed again.
bool vcdiff_decode_streaming(const std::function<bool(uint64_t pos, uint8_t* dst, size_t n)>& read_source,
                             uint64_t source_size, const uint8_t* delta, size_t delta_size,
                             const std::function<bool(const uint8_t* data, size_t n)>& write_target,
                             std::string* error = nullptr);

// One patch file applied to one source file, written to one output file (streamed; progress hears
// the target bytes written so far). The output file is left behind partial when the decode fails;
// the caller decides whether to keep it.
bool vcdiff_patch_file(const std::string& source_path, const std::string& patch_path,
                       const std::string& out_path, std::string* error,
                       const std::function<void(uint64_t done)>& progress = {});
}  // namespace host
