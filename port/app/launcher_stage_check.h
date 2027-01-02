// What a shared stage may be, to the letter (the YouGame server's checkStage has the same rules, mu-ffa/stages-server).
// A stage.json holds known fields with sane values and nothing else: an unknown field, a field given twice, an escape, a
// number out of range or a section out of order is refused, not skipped. The game finds its fields by looking for their
// names (stagebuilder/sb_editor.c), so a file that reads two ways must never reach it. A picture is a plain baseline JPEG
// of 480 x 270 as this launcher writes it: no other segment, nothing after its end. Header only, no services.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace launcher::stage_check {
constexpr size_t kMaxJson = 32000, kMaxShapeText = 767, kMaxEntryText = 255;   // the game's own buffers
struct Stage { std::string name, host = "battlefield"; int shapes = 0; bool floor = false; };

namespace detail {
using Names = std::vector<const char*>;
inline const Names kHosts{"battlefield", "finaldestination", "dreamland", "yoshistory", "fountain"};
inline const Names kMusic{"mutecity", "battlefield", "finaldestination", "fountain", "yoshistory", "corneria", "bigblue", "brinstar", "peachcastle", "greatbay", "temple", "rainbowcruise"};
inline const Names kLights{"day", "morning", "dusk", "night", "cave", "ice", "toxic", "inferno"};
inline const Names kSkies{"sky", "space", "sunset", "night", "host"};
inline const Names kKinds{"box", "wedge", "circle", "slab", "polygon"};
inline const Names kSolid{"deco", "solid", "platform", "above", "below", "topbottom"};
inline const Names kTextures{"grass", "dirt", "stone", "brick", "wood", "metal", "ice", "lava", "sand", "checker", "white", "water", "tile", "grate", "cloud", "space"};
inline const Names kProps{"tree", "bush", "rock", "crate", "pipe", "column", "flag", "torch"};
inline const Names kItems{"capsule", "crate", "barrel", "egg", "party_ball", "barrel_cannon", "bob_omb", "mr_saturn", "heart", "tomato", "starman", "bat", "beam_sword", "parasol", "green_shell", "red_shell", "ray_gun", "freezie", "food", "mine", "flipper", "super_scope", "star_rod", "lips_stick", "fan", "fire_flower", "mushroom", "poison_mushroom", "hammer", "warp_star", "screw_attack", "bunny_hood", "metal_box", "cloaking_device", "poke_ball"};
struct Effect { const char* type; Names keys; };
inline const std::vector<Effect> kEffects{
    {"none", {}}, {"move", {"period", "dx", "dy"}}, {"spin", {"period", "clockwise", "ease", "pivot"}}, {"crumble", {"period", "wear", "meteor"}},
    {"bounce", {"period", "power"}}, {"conveyor", {"period", "speed"}}, {"breakable", {"period"}}, {"swing", {"period", "angle", "length"}},
    {"pendulum", {"period", "angle", "length"}}, {"seesaw", {"period", "tilt"}}, {"bridge", {"period", "chain"}}, {"cannon", {"apex", "hold", "flight"}},
    {"loop", {"period", "width", "height"}}, {"topple", {"period", "damage", "falls"}}, {"portal", {"period", "pair", "mirror", "exit"}}, {"vine", {"period"}},
    {"log", {"period"}}, {"sand", {"period", "pit"}}, {"crater", {"period", "switch"}}, {"bumper", {"period", "up"}}, {"orb", {"period"}},
    {"lava", {"period"}}, {"water", {"period"}}, {"ram", {"period", "dir"}}};
// Every field name there is: the stage's own name may be none of them (the game would find it first).
inline const Names kFields{"name", "host", "background", "backgrounds", "music", "light", "title_card", "bake_id", "camera_distance", "blast", "camera", "spawns", "respawn", "items", "shapes", "props", "objects",
                           "kind", "solidity", "texture", "tint", "points", "behaviour", "type", "item", "mirror", "ledges", "pivot", "apex"};
inline bool in(const Names& n, const std::string& s) { for (const char* x : n) if (s == x) return true; return false; }

struct Reader {
  const std::string& t; size_t p = 0; const char* why = nullptr;
  explicit Reader(const std::string& text) : t(text) {}
  bool no(const char* w) { if (!why) why = w; return false; }
  void space() { while (p < t.size() && (t[p] == ' ' || t[p] == '\t' || t[p] == '\r' || t[p] == '\n')) ++p; }
  char peek() { space(); return p < t.size() ? t[p] : '\0'; }
  bool take(char c) { if (peek() != c) return no("damaged"); ++p; return true; }
  bool text(std::string* out, size_t most) {   // plain letters: no escape, no quote, no control character
    if (!take('"')) return false;
    const size_t at = p;
    while (p < t.size() && t[p] != '"') { const unsigned char c = (unsigned char)t[p]; if (c < 0x20 || c > 0x7E || c == '\\') return no("letters"); ++p; }
    if (p >= t.size() || p - at > most) return no("damaged");
    *out = t.substr(at, p - at); ++p; return true;
  }
  bool name_of(const Names& n, std::string* out = nullptr) { std::string s; if (!text(&s, 40)) return false; if (!in(n, s)) return no("unknown"); if (out) *out = s; return true; }
  bool flag(bool* out = nullptr) {
    space();
    for (const bool v : {true, false}) { const char* w = v ? "true" : "false"; const size_t n = std::strlen(w); if (t.compare(p, n, w) == 0) { p += n; if (out) *out = v; return true; } }
    return no("damaged");
  }
  bool number(double lo, double hi, double* out = nullptr) {
    space(); const size_t at = p;
    auto digits = [&](int most) { int n = 0; while (p < t.size() && t[p] >= '0' && t[p] <= '9') { ++p; ++n; } return n >= 1 && n <= most; };
    if (p < t.size() && t[p] == '-') ++p;
    const size_t whole = p;
    if (!digits(9) || (t[whole] == '0' && p - whole > 1)) return no("damaged");
    if (p < t.size() && t[p] == '.') { ++p; if (!digits(20)) return no("damaged"); }
    if (p < t.size() && (t[p] == 'e' || t[p] == 'E')) { ++p; if (p < t.size() && (t[p] == '-' || t[p] == '+')) ++p; if (!digits(2)) return no("damaged"); }
    const double v = std::strtod(t.substr(at, p - at).c_str(), nullptr);
    if (!std::isfinite(v) || v < lo || v > hi) return no("range");
    if (out) *out = v; return true;
  }
  template <class F> bool list(int least, int most, F&& one, int* count = nullptr) {
    if (!take('[')) return false;
    int n = 0;
    if (peek() != ']') for (;;) { if (++n > most) return no("many"); if (!one()) return false; if (peek() != ',') break; ++p; }
    if (!take(']')) return false;
    if (count) *count = n;
    return n >= least || no("few");
  }
  bool pair(double limit = 20000) { return list(2, 2, [&] { return number(-limit, limit); }); }
  template <class F> bool object(F&& field) {   // field(key) reads the value; each key once
    if (!take('{')) return false;
    std::set<std::string> seen;
    if (peek() != '}') for (;;) { std::string k; if (!text(&k, 24)) return false; if (!seen.insert(k).second) return no("twice"); if (!take(':') || !field(k)) return false; if (peek() != ',') break; ++p; }
    return take('}');
  }
  bool colour() {
    if (peek() == '[') return list(3, 3, [&] { return number(0, 255); });
    std::string s; if (!text(&s, 7)) return false;
    if (s.size() != 7 || s[0] != '#') return no("unknown");
    for (size_t i = 1; i < 7; ++i) if (!std::isxdigit((unsigned char)s[i])) return no("unknown");
    return true;
  }
  bool effect() {
    std::string type; std::set<std::string> given;
    if (!object([&](const std::string& k) {
          given.insert(k);
          if (k == "type") { std::string s; if (!text(&s, 24)) return false; for (const auto& e : kEffects) if (s == e.type) { type = s; return true; } return no("unknown"); }
          if (k == "period") return number(0, 65535);
          if (k == "dx" || k == "dy" || k == "power" || k == "speed") return number(-2000, 2000);
          if (k == "clockwise" || k == "ease" || k == "mirror" || k == "exit" || k == "switch" || k == "up") return flag();
          if (k == "pivot" || k == "apex") return pair();
          if (k == "wear") return number(0, 2000);
          if (k == "meteor") return number(0, 100);
          if (k == "angle") return number(-180, 180);
          if (k == "length") return number(0, 300);
          if (k == "tilt") return number(0, 80);
          if (k == "chain" || k == "pit") return number(0, 1);
          if (k == "hold" || k == "flight") return number(0, 120);
          if (k == "width" || k == "height") return number(-1000, 1000);
          if (k == "damage") return number(0, 999);
          if (k == "falls" || k == "dir") return name_of({"left", "right"});
          if (k == "pair") return number(0, 7);
          return no("unknown");
        })) return false;
    for (const auto& e : kEffects) if (type == e.type) { for (const auto& k : given) if (k != "type" && !in(e.keys, k)) return no("unknown"); return true; }
    return no("damaged");   // no type
  }
  bool shape(Stage* s) {
    const size_t at = (space(), p); std::string kind = "box", solid = "solid"; bool points = false;
    if (!object([&](const std::string& k) {
          if (k == "kind") return name_of(kKinds, &kind);
          if (k == "solidity") return name_of(kSolid, &solid);
          if (k == "texture") return name_of(kTextures);
          if (k == "x" || k == "y") return number(-20000, 20000);
          if (k == "w" || k == "h") return number(0.5, 4000);
          if (k == "rot") return number(-3600, 3600);
          if (k == "depth") return number(0, 500);
          if (k == "z") return number(-200, 200);
          if (k == "uvscale") return number(0, 255);
          if (k == "tint") return colour();
          if (k == "ledges" || k == "mirror") return flag();
          if (k == "baked") return number(0, 63);
          if (k == "points") return points = true, list(3, 16, [&] { return pair(); });
          if (k == "behaviour") return effect();
          return no("unknown");
        })) return false;
    if (p - at > kMaxShapeText) return no("long");
    if ((kind == "polygon") != points) return no("damaged");
    s->floor |= solid != "deco";
    return true;
  }
  bool entry(bool prop) {
    const size_t at = (space(), p); std::string kind;
    if (!object([&](const std::string& k) {
          if (k == "kind") return prop ? name_of(kProps, &kind) : name_of({"item", "flipper"}, &kind);
          if (k == "x" || k == "y") return number(-20000, 20000);
          if (prop && k == "solid") return flag();
          if (prop && k == "scale") return number(0.25, 8);
          if (prop && k == "rot") return number(-3600, 3600);
          if (prop && k == "depth") return number(0.25, 8);
          if (prop && k == "z") return number(-200, 200);
          if (!prop && k == "item") return name_of(kItems);
          if (!prop && k == "respawn") return number(0, 1092);
          return no("unknown");
        })) return false;
    return p - at <= kMaxEntryText || no("long");
  }
  bool stage(Stage* s) {
    int section = 0;
    auto next = [&](int n) { if (n <= section) return no("order"); section = n; return true; };   // the game reads the sections by what follows them
    if (!object([&](const std::string& k) {
          if (k == "name") return text(&s->name, 60) && (!in(kFields, s->name) || no("name"));
          if (k == "host") return name_of(kHosts, &s->host);
          if (k == "music") return name_of(kMusic);
          if (k == "background") return name_of(kSkies);
          if (k == "backgrounds") return list(1, 3, [&] { return name_of(kSkies); });
          if (k == "light") { if (peek() == '"' && p + 1 < t.size() && t[p + 1] != '#') return name_of(kLights); return colour(); }
          if (k == "title_card") return flag();
          if (k == "bake_id") { std::string id; if (!text(&id, 31)) return false; for (unsigned char c : id) if (!std::isalnum(c) && c != '-' && c != '_' && c != '.') return no("unknown"); return true; }
          if (k == "camera_distance") return list(2, 2, [&] { return number(0, 100000); });
          if (k == "blast" || k == "camera") return list(4, 4, [&] { return number(-20000, 20000); });
          if (k == "spawns") return list(4, 6, [&] { return pair(); });   // up to six players
          if (k == "respawn") return pair();
          if (k == "items") return list(0, 20, [&] { return pair(); });
          if (k == "shapes") return next(1) && list(1, 64, [&] { return shape(s); }, &s->shapes);
          if (k == "props") return next(2) && list(0, 32, [&] { return entry(true); });
          if (k == "objects") return next(3) && list(0, 32, [&] { return entry(false); });
          return no("unknown");
        })) return false;
    space();
    if (p != t.size()) return no("damaged");
    if (!s->shapes) return no("few");
    return s->floor || no("floor");
  }
};
}  // namespace detail

// "" when the text is a stage and only a stage; else a word for why (the server answers with a sentence).
inline std::string check(const std::string& text, Stage* out = nullptr) {
  if (text.size() < 20 || text.size() > kMaxJson) return "size";
  Stage s; detail::Reader r(text);
  if (!r.stage(&s)) return r.why ? r.why : "damaged";
  if (out) *out = s;
  return {};
}

inline bool picture(const std::string& b) {
  auto u8 = [&](size_t i) { return i < b.size() ? (unsigned)(unsigned char)b[i] : 0u; };
  auto u16 = [&](size_t i) { return u8(i) << 8 | u8(i + 1); };
  if (b.size() < 200 || b.size() > 45000 || u16(0) != 0xFFD8 || u16(b.size() - 2) != 0xFFD9) return false;
  size_t p = 2; bool size = false, tables = false, codes = false;
  for (;;) {
    if (p + 4 > b.size() || u8(p) != 0xFF) return false;
    const unsigned m = u8(p + 1), n = u16(p + 2);
    if (n < 2 || p + 2 + n > b.size()) return false;
    if (m == 0xE0) { if (n != 16 || b.compare(p + 4, 5, std::string("JFIF\0", 5)) != 0) return false; }   // no thumbnail
    else if (m == 0xDB) { if (n > 2 + 4 * 65) return false; tables = true; }
    else if (m == 0xC4) { if (n > 2 + 4 * 300) return false; codes = true; }
    else if (m == 0xDD) { if (n != 4) return false; }
    else if (m == 0xC0) {
      if (size || n != 17 || u8(p + 4) != 8 || u16(p + 5) != 270 || u16(p + 7) != 480 || u8(p + 9) != 3) return false;
      for (int c = 0; c < 3; ++c) { const unsigned f = u8(p + 11 + 3 * c); if ((f >> 4) < 1 || (f >> 4) > 2 || (f & 15) < 1 || (f & 15) > 2 || u8(p + 12 + 3 * c) > 3) return false; }
      size = true;
    }
    else if (m == 0xDA) { if (!size || !tables || !codes || n != 12 || u8(p + 4) != 3) return false; p += 2 + n; break; }
    else return false;
    p += 2 + n;
  }
  for (; p + 2 < b.size(); ++p) if (u8(p) == 0xFF) { const unsigned m = u8(p + 1); if (m != 0 && (m < 0xD0 || m > 0xD7)) return false; }   // one scan, then the end
  return true;
}
}  // namespace launcher::stage_check
