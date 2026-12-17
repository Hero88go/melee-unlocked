// SPDX-License-Identifier: GPL-2.0-or-later
#include "vcdiff.h"
// 7zTypes.h maps Win32 macro names onto errno values, while the Linux build force-includes the
// compat windows.h with their Win32 values first. Nothing here uses them either way; drop the
// compat ones so the header's own definitions do not warn. Undefining a macro that does not exist
// is not an error, so this is the header's whole set.
#undef ERROR_FILE_NOT_FOUND
#undef ERROR_ACCESS_DENIED
#undef ERROR_NO_MORE_FILES
#undef ERROR_LOCK_VIOLATION
#undef ERROR_FILE_EXISTS
#undef ERROR_DISK_FULL
#undef ERROR_NEGATIVE_SEEK
#undef ERROR_ALREADY_EXISTS
#undef ERROR_DIRECTORY
#undef ERROR_TOO_MANY_POSTS
#undef ERROR_INTERNAL_ERROR
#undef ERROR_INVALID_REPARSE_DATA
#undef ERROR_REPARSE_TAG_INVALID
#undef ERROR_REPARSE_TAG_MISMATCH
#undef ERROR_INVALID_PARAMETER
#undef ERROR_INVALID_FUNCTION
#undef ERROR_PATH_NOT_FOUND
#undef FILE_ATTRIBUTE_READONLY
#undef FILE_ATTRIBUTE_HIDDEN
#undef FILE_ATTRIBUTE_SYSTEM
#undef FILE_ATTRIBUTE_DIRECTORY
#undef FILE_ATTRIBUTE_ARCHIVE
#undef FILE_ATTRIBUTE_DEVICE
#undef FILE_ATTRIBUTE_NORMAL
#undef FILE_ATTRIBUTE_TEMPORARY
#undef FILE_ATTRIBUTE_SPARSE_FILE
#undef FILE_ATTRIBUTE_REPARSE_POINT
#undef FILE_ATTRIBUTE_COMPRESSED
#undef FILE_ATTRIBUTE_OFFLINE
#undef FILE_ATTRIBUTE_NOT_CONTENT_INDEXED
#undef FILE_ATTRIBUTE_ENCRYPTED
#undef FILE_ATTRIBUTE_UNIX_EXTENSION
#undef E_OUTOFMEMORY
#undef E_INVALIDARG
#undef MY_E_ERROR_NEGATIVE_SEEK
#include "lzma/Lzma2Dec.h"
#include <cstring>
#include <filesystem>
#include <fstream>

namespace host {
namespace {

struct Reader {
  const uint8_t* p; const uint8_t* end;
  bool ok = true;
  uint8_t byte() { if (p >= end) { ok = false; return 0; } return *p++; }
  // RFC 3284 base-128 integer, most significant group first.
  uint32_t varint() {
    uint32_t v = 0;
    for (int i = 0; i < 5; ++i) {
      uint8_t b = byte();
      v = (v << 7) | (b & 0x7F);
      if (!(b & 0x80)) return v;
    }
    ok = false; return 0;
  }
  bool has(size_t n) const { return (size_t)(end - p) >= n; }
};

enum { VCD_NOOP = 0, VCD_ADD = 1, VCD_RUN = 2, VCD_COPY = 3 };
struct Entry { uint8_t t1, s1, m1, t2, s2, m2; };

// The default code table from RFC 3284 section 5.6.
const Entry* default_table() {
  static Entry table[256];
  static bool built = false;
  if (built) return table;
  int i = 0;
  table[i++] = {VCD_RUN, 0, 0, VCD_NOOP, 0, 0};
  for (int s = 0; s <= 17; ++s) table[i++] = {VCD_ADD, (uint8_t)s, 0, VCD_NOOP, 0, 0};
  for (int m = 0; m <= 8; ++m) {
    table[i++] = {VCD_COPY, 0, (uint8_t)m, VCD_NOOP, 0, 0};
    for (int s = 4; s <= 18; ++s) table[i++] = {VCD_COPY, (uint8_t)s, (uint8_t)m, VCD_NOOP, 0, 0};
  }
  for (int m = 0; m <= 5; ++m)
    for (int a = 1; a <= 4; ++a)
      for (int s = 4; s <= 6; ++s) table[i++] = {VCD_ADD, (uint8_t)a, 0, VCD_COPY, (uint8_t)s, (uint8_t)m};
  for (int m = 6; m <= 8; ++m)
    for (int a = 1; a <= 4; ++a) table[i++] = {VCD_ADD, (uint8_t)a, 0, VCD_COPY, 4, (uint8_t)m};
  for (int m = 0; m <= 8; ++m) table[i++] = {VCD_COPY, 4, (uint8_t)m, VCD_ADD, 1, 0};
  built = true;
  return table;
}

struct AddressCache {
  static constexpr int NEAR = 4, SAME = 3;
  uint32_t near_[NEAR] = {}, same_[SAME * 256] = {};
  int next_near = 0;
  void reset() { std::memset(near_, 0, sizeof near_); std::memset(same_, 0, sizeof same_); next_near = 0; }
  void update(uint32_t addr) {
    near_[next_near] = addr; next_near = (next_near + 1) % NEAR;
    same_[addr % (SAME * 256)] = addr;
  }
  bool decode(Reader& addrs, uint32_t here, int mode, uint32_t& out) {
    if (mode == 0) out = addrs.varint();
    else if (mode == 1) out = here - addrs.varint();
    else if (mode < 2 + NEAR) out = near_[mode - 2] + addrs.varint();
    else if (mode < 2 + NEAR + SAME) out = same_[(mode - 2 - NEAR) * 256 + addrs.byte()];
    else return false;
    if (!addrs.ok) return false;
    update(out);
    return true;
  }
};

bool fail(std::string* error, const char* what) { if (error) *error = what; return false; }

// ---- DJW secondary decompression ----
// xdelta3 compresses the data/instruction/address sections of every window by default, and the
// published mod patches are those default files, so decoding them means decoding this. A faithful
// port of the decode half of xdelta3-djw.h and the bit reader of xdelta3-second.h (GPL-2.0-or-later,
// Joshua P. MacDonald): canonical Huffman tables per sector group, the code lengths themselves
// Huffman coded with a move-to-front 1/2 ordering. Bits are read least-significant-first from each
// byte; multi-bit fields assemble their first-read bit as the most significant.
namespace djw {
constexpr unsigned MAX_CODELEN = 20, TOTAL_CODES = MAX_CODELEN + 2;
constexpr unsigned RUN_1 = 1;
constexpr unsigned BASIC_CODES = 5, EXTRA_12OFFSET = BASIC_CODES + 2, EXTRA_CODES = 15, EXTRA_CODE_BITS = 4;
constexpr unsigned MAX_GROUPS = 8, GROUP_BITS = 3, SECTORSZ_MULT = 5, SECTORSZ_BITS = 5;
constexpr unsigned MAX_CLCLEN = 15, CLCLEN_BITS = 4, MAX_GBCLEN = 7, GBCLEN_BITS = 3;
constexpr unsigned ALPHABET = 256;

struct Bits {
  const uint8_t* p; const uint8_t* end;
  uint8_t byte = 0; unsigned mask = 0x100;   // 0x100: the next bit starts a fresh byte
  bool ok = true;
  unsigned take(unsigned nbits) {
    unsigned value = 0;
    for (unsigned vmask = 1u << nbits; vmask != 1;) {
      if (mask == 0x100) {
        if (p >= end) { ok = false; return 0; }
        byte = *p++; mask = 1;
      }
      vmask >>= 1;
      if (byte & mask) value |= vmask;
      mask <<= 1;
    }
    return value;
  }
};

// Canonical code lengths -> base/limit decoding tables (zlib inftrees-shaped). inorder lists the
// symbols in canonical order; a code of `bits` bits is a symbol when code <= limit[bits], at
// inorder[code - base[bits]].
void build_decoder(unsigned asize, unsigned abs_max, const uint8_t* clen,
                   uint8_t* inorder, uint32_t* base, uint32_t* limit, unsigned* min_clenp, unsigned* max_clenp) {
  uint32_t nr_clen[TOTAL_CODES] = {};
  uint32_t tmp_base[TOTAL_CODES] = {};
  for (unsigned i = 0; i < asize; ++i) ++nr_clen[clen[i] > abs_max ? abs_max : clen[i]];
  unsigned min_clen = 1;
  while (min_clen <= abs_max && !nr_clen[min_clen]) ++min_clen;
  unsigned max_clen = abs_max;
  while (max_clen && !nr_clen[max_clen]) --max_clen;
  tmp_base[min_clen] = 0; base[min_clen] = 0;
  limit[min_clen] = nr_clen[min_clen] - 1;
  for (unsigned i = min_clen + 1; i <= max_clen; ++i) {
    const uint32_t last_limit = (limit[i - 1] + 1) << 1;
    tmp_base[i] = tmp_base[i - 1] + nr_clen[i - 1];
    limit[i] = last_limit + nr_clen[i] - 1;
    base[i] = last_limit - tmp_base[i];
  }
  for (unsigned i = 0; i < asize; ++i)
    if (clen[i]) inorder[tmp_base[clen[i]]++] = (uint8_t)i;
  *min_clenp = min_clen;
  *max_clenp = max_clen;
}

bool decode_symbol(Bits& bits, const uint8_t* inorder, const uint32_t* base, const uint32_t* limit,
                   unsigned min_clen, unsigned max_clen, unsigned* sym, unsigned max_sym) {
  uint32_t code = 0;
  unsigned nbits = 0;
  for (;;) {
    if (nbits == max_clen) return false;
    if (bits.mask == 0x100) {
      if (bits.p >= bits.end) { bits.ok = false; return false; }
      bits.byte = *bits.p++; bits.mask = 1;
    }
    ++nbits;
    code <<= 1;
    if (bits.byte & bits.mask) code |= 1;
    bits.mask <<= 1;
    if (nbits >= min_clen && code <= limit[nbits]) {
      if (base[nbits] <= code && code - base[nbits] <= max_sym) { *sym = inorder[code - base[nbits]]; return true; }
      return false;
    }
  }
}

unsigned update_mtf(uint8_t* mtf, unsigned i) {
  const unsigned sym = mtf[i];
  for (; i; --i) mtf[i] = mtf[i - 1];
  mtf[0] = (uint8_t)sym;
  return sym;
}

void init_clen_mtf(uint8_t* mtf) {
  static const uint8_t basic[BASIC_CODES] = {4, 5, 6, 7, 8};
  static const uint8_t extra[EXTRA_CODES] = {9, 10, 3, 11, 2, 12, 13, 1, 14, 15, 16, 17, 18, 19, 20};
  unsigned at = 0;
  mtf[at++] = 0;
  for (uint8_t b : basic) mtf[at++] = b;
  for (uint8_t e : extra) mtf[at++] = e;
}

// elts MTF-coded values into `values`; run codes compact repeats of the last value, and for the
// per-group code lengths (skip_offset nonzero) a zero in the previous group implies a zero here.
bool decode_1_2(Bits& bits, const uint8_t* inorder, const uint32_t* base, const uint32_t* limit,
                const unsigned* minlen, const unsigned* maxlen, uint8_t* mtfvals,
                unsigned elts, unsigned skip_offset, uint8_t* values) {
  unsigned n = 0, rep = 0, mtf = 0, s = 0;
  while (n < elts) {
    if (skip_offset && n >= skip_offset && values[n - skip_offset] == 0) { values[n++] = 0; continue; }
    if (rep) { values[n++] = mtfvals[0]; --rep; continue; }
    if (mtf) { values[n++] = (uint8_t)update_mtf(mtfvals, mtf); mtf = 0; continue; }
    if (!decode_symbol(bits, inorder, base, limit, *minlen, *maxlen, &mtf, TOTAL_CODES)) return false;
    if (mtf <= RUN_1) { rep = (mtf + 1) << s; mtf = 0; ++s; }
    else { mtf -= 1; s = 0; }
  }
  return rep == 0;
}

// The whole compressed section -> exactly `out_size` bytes, consuming the input to its end.
bool inflate(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size, std::string* error) {
  Bits bits{in, in + in_size};
  unsigned groups = bits.take(GROUP_BITS) + 1;
  unsigned sector_size;
  if (groups > 1) sector_size = (bits.take(SECTORSZ_BITS) + 1) * SECTORSZ_MULT;
  else sector_size = (unsigned)out_size;
  if (!bits.ok) return fail(error, "truncated secondary stream");
  const unsigned sectors = 1 + (unsigned)(out_size - 1) / sector_size;

  // The code lengths of every group's table are themselves Huffman coded; build that decoder first.
  uint8_t cl_clen[TOTAL_CODES] = {};
  {
    const unsigned num_codes = bits.take(EXTRA_CODE_BITS) + EXTRA_12OFFSET;
    if (!bits.ok) return fail(error, "truncated secondary stream");
    for (unsigned i = 0; i < num_codes && i < TOTAL_CODES; ++i) cl_clen[i] = (uint8_t)bits.take(CLCLEN_BITS);
    if (!bits.ok) return fail(error, "truncated secondary stream");
  }
  uint8_t cl_inorder[TOTAL_CODES] = {};
  uint32_t cl_base[TOTAL_CODES + 2] = {}, cl_limit[TOTAL_CODES + 2] = {};
  unsigned cl_minlen, cl_maxlen;
  build_decoder(TOTAL_CODES, MAX_CLCLEN, cl_clen, cl_inorder, cl_base, cl_limit, &cl_minlen, &cl_maxlen);
  uint8_t cl_mtf[TOTAL_CODES];
  init_clen_mtf(cl_mtf);

  // Every group's alphabet code lengths, all groups in one flat array (a zero in the previous
  // group's table implies a zero in this one's, which decode_1_2 exploits).
  std::vector<uint8_t> clen(groups * ALPHABET, 0);
  if (!decode_1_2(bits, cl_inorder, cl_base, cl_limit, &cl_minlen, &cl_maxlen, cl_mtf,
                  groups * ALPHABET, ALPHABET, clen.data()))
    return fail(error, "bad secondary code lengths");

  std::vector<uint8_t> inorder(groups * ALPHABET, 0);
  std::vector<uint32_t> base(groups * TOTAL_CODES, 0), limit(groups * TOTAL_CODES, 0);
  std::vector<unsigned> minlen(groups, 0), maxlen(groups, 0);
  for (unsigned gp = 0; gp < groups; ++gp)
    build_decoder(ALPHABET, MAX_CODELEN, clen.data() + gp * ALPHABET,
                  inorder.data() + gp * ALPHABET, base.data() + gp * TOTAL_CODES, limit.data() + gp * TOTAL_CODES,
                  &minlen[gp], &maxlen[gp]);

  // The per-sector group selector, itself a Huffman-coded MTF sequence, only when groups > 1.
  std::vector<uint8_t> sel_group;
  if (groups > 1) {
    uint8_t sel_clen[MAX_GROUPS + 1] = {};
    uint8_t sel_mtf[MAX_GROUPS + 1] = {};
    for (unsigned gp = 0; gp < groups + 1; ++gp) { sel_clen[gp] = (uint8_t)bits.take(GBCLEN_BITS); sel_mtf[gp] = (uint8_t)gp; }
    if (!bits.ok) return fail(error, "truncated secondary stream");
    uint8_t sel_inorder[MAX_GROUPS + 2] = {};
    uint32_t sel_base[MAX_GBCLEN + 2] = {}, sel_limit[MAX_GBCLEN + 2] = {};
    unsigned sel_minlen, sel_maxlen;
    build_decoder(groups + 1, MAX_GBCLEN, sel_clen, sel_inorder, sel_base, sel_limit, &sel_minlen, &sel_maxlen);
    sel_group.resize(sectors);
    if (!decode_1_2(bits, sel_inorder, sel_base, sel_limit, &sel_minlen, &sel_maxlen, sel_mtf,
                    sectors, 0, sel_group.data()))
      return fail(error, "bad secondary group selectors");
  }

  uint8_t* outp = out;
  for (unsigned c = 0; c < sectors; ++c) {
    unsigned gp = 0;
    if (groups > 1) {
      gp = sel_group[c];
      if (gp >= groups) return fail(error, "bad secondary group selector");
    }
    unsigned n = sector_size;
    if ((size_t)(out + out_size - outp) < n) n = (unsigned)(out + out_size - outp);
    while (n--) {
      unsigned sym;
      if (!decode_symbol(bits, inorder.data() + gp * ALPHABET, base.data() + gp * TOTAL_CODES, limit.data() + gp * TOTAL_CODES,
                         minlen[gp], maxlen[gp], &sym, ALPHABET))
        return fail(error, "bad secondary coding");
      *outp++ = (uint8_t)sym;
    }
  }
  if ((size_t)(outp - out) != out_size) return fail(error, "secondary decoder short output");
  if (bits.p != bits.end) return fail(error, "secondary decoder finished with unused input");
  return true;
}
}  // namespace djw

// ---- LZMA secondary decompression ----
// xdelta3 3.1.x compresses with LZMA2 in an xz container (LZMA_CHECK_NONE); the chained Diet diff
// patches are those files. The xz stream is one continuous stream per section type, spanning every
// window: its stream and block headers appear in the type's first compressed section only, and the
// LZMA2 data continues across sections from then on. The framing is thin enough to parse here; the
// LZMA2 data itself goes through the public-domain LZMA SDK decoder the build already carries for
// RVZ disc images.
namespace xz {

uint32_t crc32(const uint8_t* data, size_t size) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < size; ++i) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

// xz multibyte integer: little-endian base-128, the continuation bit set on all but the last byte.
bool varint(const uint8_t*& p, const uint8_t* end, uint64_t* out) {
  uint64_t v = 0;
  for (int i = 0; i < 9; ++i) {
    if (p >= end) return false;
    const uint8_t b = *p++;
    v |= (uint64_t)(b & 0x7F) << (7 * i);
    if (!(b & 0x80)) { *out = v; return true; }
  }
  return false;
}

uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void* lz_alloc(ISzAllocPtr, size_t size) { return malloc(size); }
void lz_free(ISzAllocPtr, void* ptr) { free(ptr); }

const ISzAlloc kAlloc{lz_alloc, lz_free};

// One section type's continuous stream, fed section by section. Input bytes are buffered so the
// xz headers and the LZMA2 chunk boundaries may straddle sections freely; exactly `out_size` bytes
// come out of each compressed section, as its varint size prefix says.
struct Pipe {
  CLzma2Dec dec{};
  bool allocated = false;
  bool ready = false;
  std::vector<uint8_t> pending;
  Pipe() { Lzma2Dec_CONSTRUCT(&dec); }
  ~Pipe() { if (allocated) Lzma2Dec_Free(&dec, &kAlloc); }
  Pipe(const Pipe&) = delete;
  Pipe& operator=(const Pipe&) = delete;

  // The xz stream header and the one block's header, taken off the front of pending. In any valid
  // stream these complete inside the first compressed section: output cannot precede them.
  bool headers(std::string* error) {
    static const uint8_t xz_magic[6] = {0xFD, 0x37, 0x7A, 0x58, 0x5A, 0x00};
    if (pending.size() < 13) return fail(error, "truncated xz stream header");
    const uint8_t* in = pending.data();
    if (std::memcmp(in, xz_magic, 6) != 0) return fail(error, "bad xz stream header");
    if (in[6] != 0) return fail(error, "bad xz stream flags");
    if (crc32(in + 6, 2) != le32(in + 8)) return fail(error, "xz stream header checksum mismatch");
    const size_t header_size = ((size_t)in[12] + 1) * 4;
    if (header_size < 8) return fail(error, "bad xz block header");
    if (pending.size() < 12 + header_size) return fail(error, "truncated xz block header");
    const uint8_t* p = in + 12;
    if (crc32(p, header_size - 4) != le32(p + header_size - 4)) return fail(error, "xz block header checksum mismatch");
    const uint8_t flags = p[1];
    if ((flags & 0x3C) != 0 || (flags & 0x03) != 0) return fail(error, "unsupported xz block layout");
    const uint8_t* hp = p + 2;
    const uint8_t* hend = p + header_size - 4;
    uint64_t v;
    if ((flags & 0x40) && !xz::varint(hp, hend, &v)) return fail(error, "bad xz block header");
    if ((flags & 0x80) && !xz::varint(hp, hend, &v)) return fail(error, "bad xz block header");
    // The one filter must be LZMA2 (0x21) with a single property byte.
    if (!xz::varint(hp, hend, &v) || v != 0x21) return fail(error, "the xz stream is not LZMA2");
    if (!xz::varint(hp, hend, &v) || v != 1 || hp >= hend) return fail(error, "bad xz filter properties");
    // Allocate (not AllocateProbs): the dictionary itself must persist across sections — the stream
    // refers back over section boundaries — and it is the decode buffer DecodeToBuf copies out of.
    // The dictionary is sized by this one patch-controlled byte and each of the three section pipes
    // keeps its own, so cap it before allocation: 30 is a 128 MiB dictionary, an order of magnitude
    // past what the published patches encode with, where 40 would mean a 4 GiB allocation per pipe.
    if (*hp > 30) return fail(error, "the lzma dictionary size is beyond the patching budget");
    if (Lzma2Dec_Allocate(&dec, *hp, &kAlloc) != SZ_OK) return fail(error, "lzma decoder allocation failed");
    allocated = true;
    Lzma2Dec_Init(&dec);
    pending.erase(pending.begin(), pending.begin() + 12 + (ptrdiff_t)header_size);
    ready = true;
    return true;
  }

  bool inflate(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size, std::string* error) {
    pending.insert(pending.end(), in, in + in_size);
    if (!ready && !headers(error)) return false;
    size_t produced = 0;
    while (produced < out_size) {
      SizeT got = out_size - produced, used = pending.size();
      ELzmaStatus status;
      const SRes r = Lzma2Dec_DecodeToBuf(&dec, out + produced, &got, pending.data(), &used, LZMA_FINISH_ANY, &status);
      pending.erase(pending.begin(), pending.begin() + (ptrdiff_t)used);
      produced += got;
      if (r != SZ_OK) return fail(error, "lzma decoding error");
      if (!got && !used) break;   // no progress: the section ran out of input early
    }
    if (produced != out_size) return fail(error, "compressed section short output");
    return true;
  }
};
}  // namespace xz

}  // namespace

bool vcdiff_decode_streaming(const std::function<bool(uint64_t pos, uint8_t* dst, size_t n)>& read_source,
                             uint64_t source_size, const uint8_t* delta, size_t delta_size,
                             const std::function<bool(const uint8_t* data, size_t n)>& write_target,
                             std::string* error) {
  Reader r{delta, delta + delta_size};
  if (delta_size < 5 || delta[0] != 0xD6 || delta[1] != 0xC3 || delta[2] != 0xC4 || delta[3] != 0x00) return fail(error, "not a VCDIFF stream");
  r.p += 4;
  uint8_t hdr = r.byte();
  int secondary = 0;
  if (hdr & 0x01) {
    // The compressor ID byte follows the header indicator: 1 DJW (the encoder's default), 2 LZMA,
    // 16 the legacy FGK. The published mod patches are all DJW; the others are refused by name.
    const uint8_t id = r.byte();
    if (id == 1) secondary = 1;
    else if (id == 2) secondary = 2;
    else if (id == 16) return fail(error, "FGK secondary compression not supported");
    else return fail(error, "unknown secondary compressor");
  }
  if (hdr & 0x02) return fail(error, "custom code table not supported");
  if (hdr & 0x04) { uint32_t n = r.varint(); if (!r.has(n)) return fail(error, "truncated app header"); r.p += n; }
  const Entry* table = default_table();
  AddressCache cache;
  xz::Pipe pipes[3];   // the data/instruction/address streams of an LZMA-compressed file
  while (r.p < r.end) {
    uint8_t win = r.byte();
    uint32_t seg_len = 0, seg_pos = 0;
    if (win & 0x03) {
      seg_len = r.varint();
      seg_pos = r.varint();
      if (win & 0x01) { if ((uint64_t)seg_pos + seg_len > source_size) return fail(error, "source segment out of range"); }
      else return fail(error, "target-segment windows not supported");
    }
    uint32_t delta_len = r.varint(); (void)delta_len;
    uint32_t target_len = r.varint();
    if (target_len > 128u << 20) return fail(error, "implausible target window");
    uint8_t delta_ind = r.byte();
    if (delta_ind & ~0x07) return fail(error, "unrecognized delta indicator bits");
    if (delta_ind && !secondary) return fail(error, "compressed sections without a secondary compressor");
    uint32_t data_len = r.varint(), inst_len = r.varint(), addr_len = r.varint();
    // xdelta3 sets VCD_ADLER32 by default: four big-endian checksum bytes of the window's target,
    // verified after the decode below.
    uint32_t want_adler = 0;
    if (win & 0x04) {
      if (!r.has(4)) return fail(error, "truncated window checksum");
      for (int i = 0; i < 4; ++i) want_adler = (want_adler << 8) | r.byte();
    }
    if (!r.ok || !r.has((size_t)data_len + inst_len + addr_len)) return fail(error, "truncated window");
    // Compressed sections hold a varint decompressed size and then the compressed stream; DJW
    // sections inflate independently, while LZMA2 is one continuous stream per section type, fed
    // here section by section. The plain ones are read in place.
    std::vector<uint8_t> plain[3];
    const uint8_t* section_bytes[3] = {r.p, r.p + data_len, r.p + data_len + inst_len};
    size_t section_size[3] = {data_len, inst_len, addr_len};
    for (int sect = 0; sect < 3; ++sect) {
      if (!(delta_ind & (1u << sect))) continue;
      Reader packed{section_bytes[sect], section_bytes[sect] + section_size[sect]};
      const uint32_t dec_size = packed.varint();
      if (!packed.ok || !dec_size || dec_size > 256u << 20) return fail(error, "bad compressed section size");
      plain[sect].resize(dec_size);
      const size_t head = (size_t)(packed.p - section_bytes[sect]);
      const bool inflated = secondary == 1
          ? djw::inflate(packed.p, section_size[sect] - head, plain[sect].data(), dec_size, error)
          : pipes[sect].inflate(packed.p, section_size[sect] - head, plain[sect].data(), dec_size, error);
      if (!inflated) return false;
      section_bytes[sect] = plain[sect].data();
      section_size[sect] = dec_size;
    }
    Reader data{section_bytes[0], section_bytes[0] + section_size[0]};
    Reader inst{section_bytes[1], section_bytes[1] + section_size[1]};
    Reader addrs{section_bytes[2], section_bytes[2] + section_size[2]};
    r.p += data_len + inst_len + addr_len;
    // Window working buffer: [source segment][new target bytes]; copies may reference both.
    std::vector<uint8_t> window;
    window.reserve(seg_len + target_len);
    if (seg_len) {
      window.resize(seg_len);
      if (!read_source(seg_pos, window.data(), seg_len)) return fail(error, "the source could not be read");
    }
    cache.reset();
    while (inst.p < inst.end) {
      const Entry& e = table[inst.byte()];
      for (int half = 0; half < 2; ++half) {
        uint8_t type = half ? e.t2 : e.t1, size8 = half ? e.s2 : e.s1, mode = half ? e.m2 : e.m1;
        if (type == VCD_NOOP) continue;
        uint32_t size = size8 ? size8 : inst.varint();
        if (!inst.ok) return fail(error, "bad instruction stream");
        // The instruction must fit the window's remaining bytes, not just its total length: a
        // stream of full-length COPYs is otherwise valid until the final length check, after
        // having allocated target_len per instruction — a decompression bomb from a tiny patch.
        const size_t produced = window.size() - seg_len;
        if (size > target_len || produced + size > (size_t)target_len)
          return fail(error, "instruction larger than its window");
        if (type == VCD_ADD) {
          if (!data.has(size)) return fail(error, "ADD past data section");
          window.insert(window.end(), data.p, data.p + size); data.p += size;
        } else if (type == VCD_RUN) {
          uint8_t b = data.byte();
          if (!data.ok) return fail(error, "RUN past data section");
          window.insert(window.end(), size, b);
        } else {
          uint32_t addr;
          const uint32_t here = (uint32_t)window.size();
          if (!cache.decode(addrs, here, mode, addr)) return fail(error, "bad COPY address");
          if (addr >= here) return fail(error, "COPY address out of range");
          if ((uint64_t)addr + size <= here) {
            // The usual case by far (megabyte-long runs copying disc regions): one move.
            window.resize(here + size);
            std::memmove(window.data() + here, window.data() + addr, size);
          } else {
            // Overlap replicates the pattern as it grows; the byte is copied out before the push
            // so the vector re-allocating can never invalidate the read.
            window.reserve(here + size);
            for (uint32_t k = 0; k < size; ++k) { const uint8_t replicated = window[addr + k]; window.push_back(replicated); }
          }
        }
      }
    }
    if (window.size() < seg_len || window.size() - seg_len != target_len) return fail(error, "window length mismatch");
    if (win & 0x04) {
      uint32_t a = 1, b = 0;
      const uint8_t* q = window.data() + seg_len;
      for (uint32_t i = 0; i < target_len; ++i) {
        a = (a + q[i]) % 65521;
        b = (b + a) % 65521;
      }
      if (((b << 16) | a) != want_adler) return fail(error, "window checksum mismatch");
    }
    if (!write_target(window.data() + seg_len, target_len)) return fail(error, "the output could not be written");
  }
  return r.ok;
}

bool vcdiff_decode(const uint8_t* source, size_t source_size, const uint8_t* delta, size_t delta_size,
                   std::vector<uint8_t>& target, std::string* error) {
  target.clear();
  return vcdiff_decode_streaming(
      [&](uint64_t pos, uint8_t* dst, size_t n) {
        if (pos + n > source_size) return false;
        if (n) std::memcpy(dst, source + pos, n);
        return true;
      },
      source_size, delta, delta_size,
      [&](const uint8_t* data, size_t n) { target.insert(target.end(), data, data + n); return true; }, error);
}

bool vcdiff_patch_file(const std::string& source_path, const std::string& patch_path,
                       const std::string& out_path, std::string* error,
                       const std::function<void(uint64_t done)>& progress) {
  namespace fs = std::filesystem;
  std::error_code ec;
  // The output opens with ios::trunc before the first byte of either input is read, so a path
  // that identifies the source or the patch — however spelled, linked or cased — must never
  // reach that open. equivalent() answers true file identity but needs both files to exist,
  // and a non-existent output truncates nothing yet; the canonical spelling catches the rest.
  const fs::path out_p = fs::u8path(out_path);
  std::error_code ec1, ec2;
  const bool out_exists = fs::exists(out_p, ec1);
  if (!ec1 && out_exists) {
    if (fs::equivalent(out_p, fs::u8path(source_path), ec2) && !ec2)
      return fail(error, "the output path is the source file");
    if (fs::equivalent(out_p, fs::u8path(patch_path), ec2) && !ec2)
      return fail(error, "the output path is the patch file");
  }
  const fs::path out_canon = fs::weakly_canonical(out_p, ec1);
  if (!ec1) {
    if (out_canon == fs::weakly_canonical(fs::u8path(source_path), ec2) && !ec2)
      return fail(error, "the output path is the source file");
    if (out_canon == fs::weakly_canonical(fs::u8path(patch_path), ec2) && !ec2)
      return fail(error, "the output path is the patch file");
  }
  const uint64_t source_size = fs::file_size(fs::u8path(source_path), ec);
  if (ec) return fail(error, "the source file could not be opened");
  std::ifstream patch(fs::u8path(patch_path), std::ios::binary);
  if (!patch) return fail(error, "the patch file could not be opened");
  const uint64_t patch_size = fs::file_size(fs::u8path(patch_path), ec);
  std::vector<uint8_t> delta((std::istreambuf_iterator<char>(patch)), std::istreambuf_iterator<char>());
  // The buf iterators never set the stream's eof bit; the byte count is the check.
  if (delta.empty() || ec || delta.size() != patch_size) return fail(error, "the patch file could not be read");
  std::ifstream source(fs::u8path(source_path), std::ios::binary);
  if (!source) return fail(error, "the source file could not be opened");
  std::ofstream out(fs::u8path(out_path), std::ios::binary | std::ios::trunc);
  if (!out) return fail(error, "the output file could not be opened");
  uint64_t written = 0;
  const bool ok = vcdiff_decode_streaming(
      [&](uint64_t pos, uint8_t* dst, size_t n) {
        if (!n) return true;
        source.seekg((std::streamoff)pos, std::ios::beg);
        source.read((char*)dst, (std::streamsize)n);
        return source.good() || (uint64_t)source.gcount() == n;
      },
      source_size, delta.data(), delta.size(),
      [&](const uint8_t* data, size_t n) {
        out.write((const char*)data, (std::streamsize)n);
        if (!out) return false;
        written += n;
        if (progress) progress(written);
        return true;
      },
      error);
  out.close();
  if (!out) return fail(error, "the output file could not be written");
  return ok;
}

}  // namespace host
