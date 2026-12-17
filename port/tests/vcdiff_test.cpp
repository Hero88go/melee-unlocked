// VCDIFF decoder: a hand-assembled delta with COPY, ADD and RUN against a source buffer, then the
// real xdelta3-encoded fixtures in tests/data/vcdiff (plain and DJW secondary compression), the
// streaming file patching and the malformed-input refusals.
#include "vcdiff.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
static void check(bool ok, const char* what) { if (!ok) { std::printf("FAIL: %s\n", what); std::fflush(stdout); std::exit(1); } }
static std::vector<uint8_t> read_all(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
int main(int argc, char** argv) {
  const char* source = "hello world";
  // Window: source segment = whole source (11 bytes at 0). Target "hello there!!!" (14 bytes):
  //   COPY size 5 mode 0 addr 0   -> "hello"   (code table index 20 = COPY size 5? index 19 is size 0; 20 = size 4; 21 = size 5)
  //   ADD size 6 " there"         -> index 7 (ADD size 6)
  //   RUN size 3 '!'              -> index 0 with size varint 3, data '!'
  std::vector<uint8_t> d = {0xD6, 0xC3, 0xC4, 0x00, 0x00};
  std::vector<uint8_t> data = {' ', 't', 'h', 'e', 'r', 'e', '!'};
  std::vector<uint8_t> inst = {21, 7, 0, 3};
  std::vector<uint8_t> addr = {0};
  std::vector<uint8_t> w = {0x01, 11, 0};   // win_indicator VCD_SOURCE, segment length 11, position 0
  std::vector<uint8_t> body = {14, 0, (uint8_t)data.size(), (uint8_t)inst.size(), (uint8_t)addr.size()};
  body.insert(body.end(), data.begin(), data.end());
  body.insert(body.end(), inst.begin(), inst.end());
  body.insert(body.end(), addr.begin(), addr.end());
  w.push_back((uint8_t)body.size());   // length of the delta encoding
  w.insert(w.end(), body.begin(), body.end());
  d.insert(d.end(), w.begin(), w.end());
  std::vector<uint8_t> out; std::string err;
  bool ok = host::vcdiff_decode((const uint8_t*)source, std::strlen(source), d.data(), d.size(), out, &err);
  check(ok, err.c_str());
  std::string s(out.begin(), out.end());
  check(s == "hello there!!!", ("unexpected output: " + s).c_str());
  // Second window copying from earlier in the same window (overlapping RUN-like copy via COPY mode 1 HERE).
  std::vector<uint8_t> d2 = {0xD6, 0xC3, 0xC4, 0x00, 0x00, 0x00};   // no source segment
  std::vector<uint8_t> inst2 = {3, 20, 20};   // ADD 2 "ab", COPY 4 mode 0 addr 0 -> "abab", COPY 4 mode 0 addr 2 -> "abab"
  std::vector<uint8_t> data2 = {'a', 'b'};
  std::vector<uint8_t> addr2 = {0, 2};
  std::vector<uint8_t> body2 = {10, 0, 2, 3, 2};
  body2.insert(body2.end(), data2.begin(), data2.end()); body2.insert(body2.end(), inst2.begin(), inst2.end()); body2.insert(body2.end(), addr2.begin(), addr2.end());
  d2.push_back((uint8_t)body2.size()); d2.insert(d2.end(), body2.begin(), body2.end());
  ok = host::vcdiff_decode(nullptr, 0, d2.data(), d2.size(), out, &err);
  check(ok, err.c_str());
  s.assign(out.begin(), out.end());
  check(s == "ababababab", ("overlapping copy output: " + s).c_str());
  std::puts("VCDIFF COPY/ADD/RUN, address cache and overlapping copies passed");

  // A window whose instructions emit more than its declared target length is refused before the
  // allocation, not just at the final length check: the same shape as the second window above,
  // but declaring a target of 5 where the instructions produce 10.
  {
    std::vector<uint8_t> bomb = {0xD6, 0xC3, 0xC4, 0x00, 0x00, 0x00};
    std::vector<uint8_t> binst = {3, 20, 20};
    std::vector<uint8_t> bdata = {'a', 'b'};
    std::vector<uint8_t> baddr = {0, 2};
    std::vector<uint8_t> bbody = {5, 0, 2, 3, 2};   // target_len 5, but COPYs alone emit 8
    bbody.insert(bbody.end(), bdata.begin(), bdata.end());
    bbody.insert(bbody.end(), binst.begin(), binst.end());
    bbody.insert(bbody.end(), baddr.begin(), baddr.end());
    bomb.push_back((uint8_t)bbody.size());
    bomb.insert(bomb.end(), bbody.begin(), bbody.end());
    std::vector<uint8_t> boom_out;
    err.clear();
    check(!host::vcdiff_decode(nullptr, 0, bomb.data(), bomb.size(), boom_out, &err),
          "a window overproducing its target length is refused");
    // And the boundary is exact: a target of 10 accepts the same instructions (regression guard
    // against refusing exactly-full windows).
    std::vector<uint8_t> exact(bomb);
    exact[7] = 10;   // the target_len byte of the one window
    boom_out.clear(); err.clear();
    check(host::vcdiff_decode(nullptr, 0, exact.data(), exact.size(), boom_out, &err),
          "an exactly-full window is accepted");
  }

  // The output path must never be one of the inputs, however spelled: patching in place would
  // truncate the source before its first COPY reads it.
  {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path tmp = fs::temp_directory_path(ec) / ("vcdiff-alias-" + std::to_string((unsigned long long)std::time(nullptr)));
    fs::create_directories(tmp, ec);
    check(!ec, "alias temporary directory");
    const std::string src = (tmp / "source.bin").u8string();
    const std::string patch = (tmp / "patch.xdelta").u8string();
    { std::ofstream(src, std::ios::binary).write("abc", 3); }
    { std::ofstream(patch, std::ios::binary).write("x", 1); }
    err.clear();
    check(!host::vcdiff_patch_file(src, patch, src, &err), "output as the source file is refused");
    check(read_all(src).size() == 3, "the source survives the refused patch");
    err.clear();
    check(!host::vcdiff_patch_file(src, patch, patch, &err), "output as the patch file is refused");
    err.clear();
    const std::string spelled = (tmp / "sub" / ".." / "source.bin").u8string();
    check(!host::vcdiff_patch_file(src, patch, spelled, &err), "output spelling the source is refused");
    fs::remove_all(tmp, ec);
  }
  std::puts("VCDIFF overproduction and input-aliasing refusals passed");

  // The fixtures xdelta3 encodes with -S none, -S djw (the 3.0.x default the published patches
  // use) and -S lzma (the 3.1.x default): adler32-checked windows either way, so decoding without
  // a checksum mismatch is itself strong verification; the bytes are compared as well.
  check(argc >= 2, "usage: vcdiff_test <tests/data/vcdiff dir>");
  const std::string dir = argv[1];
  const std::vector<uint8_t> fx_src = read_all(dir + "/fx_src.bin");
  const std::vector<uint8_t> fx_tgt = read_all(dir + "/fx_tgt.bin");
  check(!fx_src.empty() && !fx_tgt.empty(), "fixture files readable");
  // fx_multi is the same pair encoded with a tiny input window: fourteen windows whose compressed
  // sections are slices of one continuous xz stream per section type, the way the real chained
  // patches are cut. A decoder expecting each section to open with a fresh xz stream header fails it.
  for (const char* patch_name : {"fx_plain.xdelta", "fx_djw.xdelta", "fx_lzma.xdelta", "fx_multi.xdelta"}) {
    const std::vector<uint8_t> patch = read_all(dir + std::string("/") + patch_name);
    check(!patch.empty(), patch_name);
    std::vector<uint8_t> memory_out;
    ok = host::vcdiff_decode(fx_src.data(), fx_src.size(), patch.data(), patch.size(), memory_out, &err);
    check(ok, (std::string(patch_name) + " in-memory: " + err).c_str());
    check(memory_out == fx_tgt, (std::string(patch_name) + " in-memory bytes differ").c_str());
    // The streaming file patcher agrees with the in-memory decode.
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path tmp = fs::temp_directory_path(ec) /
        ("vcdiff-test-" + std::to_string((unsigned long long)std::time(nullptr)) + "-" + patch_name);
    fs::create_directories(tmp, ec);
    check(!ec, "temporary directory");
    const std::string src_path = (tmp / "source file.bin").u8string();
    const std::string out_path = (tmp / "patched out.bin").u8string();
    const std::string patch_path = (tmp / "patch.xdelta").u8string();
    { std::ofstream(src_path, std::ios::binary).write((const char*)fx_src.data(), (std::streamsize)fx_src.size()); }
    { std::ofstream(patch_path, std::ios::binary).write((const char*)patch.data(), (std::streamsize)patch.size()); }
    err.clear();
    ok = host::vcdiff_patch_file(src_path, patch_path, out_path, &err);
    check(ok, (std::string(patch_name) + " patch file: " + err).c_str());
    check(read_all(out_path) == fx_tgt, (std::string(patch_name) + " patched bytes differ").c_str());
  }

  // Corrupting one byte inside the first window's sections must fail the decode (the window
  // checksum, or a structural error), never produce silent output.
  {
    std::vector<uint8_t> patch = read_all(dir + "/fx_djw.xdelta");
    check(patch.size() > 200, "fixture large enough to corrupt");
    patch[200] ^= 0xFF;
    std::vector<uint8_t> memory_out;
    err.clear();
    check(!host::vcdiff_decode(fx_src.data(), fx_src.size(), patch.data(), patch.size(), memory_out, &err),
          "a corrupted compressed stream is refused");
    patch = read_all(dir + "/fx_plain.xdelta");
    patch[200] ^= 0xFF;
    memory_out.clear(); err.clear();
    check(!host::vcdiff_decode(fx_src.data(), fx_src.size(), patch.data(), patch.size(), memory_out, &err),
          "a corrupted plain stream is refused");
  }
  // The LZMA2 property byte sizes the dictionary allocation: the fixture encodes with 12 (a 256 KiB
  // dictionary) at offset 67, right after its 0x21/0x01 filter id and size. Writing 40 there asks for
  // a 4 GiB allocation per section pipe and must be refused by the budget, before any allocation.
  // The byte sits inside the xz block header's crc32 coverage, so the checksum at bytes 71-74 is
  // patched along with it (recomputed over the mutated header) to reach the budget check at all.
  {
    std::vector<uint8_t> patch = read_all(dir + "/fx_lzma.xdelta");
    check(patch.size() > 75 && patch[65] == 0x21 && patch[66] == 0x01 && patch[67] == 12,
          "lzma fixture layout as expected");
    patch[67] = 40;
    patch[71] = 0xe6; patch[72] = 0xa0; patch[73] = 0x11; patch[74] = 0xb3;
    std::vector<uint8_t> memory_out;
    err.clear();
    check(!host::vcdiff_decode(fx_src.data(), fx_src.size(), patch.data(), patch.size(), memory_out, &err) &&
          err.find("dictionary") != std::string::npos,
          "an out-of-budget lzma dictionary is refused by name");
  }
  // Garbage and truncations are refused with a reason.
  {
    const uint8_t junk[] = {'n', 'o', 't', ' ', 'a', ' ', 'p', 'a', 't', 'c', 'h'};
    std::vector<uint8_t> memory_out;
    err.clear();
    check(!host::vcdiff_decode(fx_src.data(), fx_src.size(), junk, sizeof junk, memory_out, &err) && !err.empty(),
          "garbage refused with a reason");
    std::vector<uint8_t> patch = read_all(dir + "/fx_djw.xdelta");
    patch.resize(patch.size() / 2);
    memory_out.clear(); err.clear();
    check(!host::vcdiff_decode(fx_src.data(), fx_src.size(), patch.data(), patch.size(), memory_out, &err),
          "a truncated stream is refused");
  }
  std::puts("VCDIFF real-encoder fixtures, DJW secondary compression, streaming file patching and refusals passed");
}
