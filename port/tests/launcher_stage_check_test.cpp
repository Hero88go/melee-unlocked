// What a shared stage and its picture may be (port/app/launcher_stage_check.h): real stages pass, anything else does not.
#include "launcher_stage_check.h"
#include <cstdio>
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)
using launcher::stage_check::check; using launcher::stage_check::picture;
static std::string swap(std::string s, const std::string& a, const std::string& b) { const size_t i = s.find(a); if (i == std::string::npos) std::abort(); return s.replace(i, a.size(), b); }
int main() {
  // As the game's Stage Builder writes one (sb_editor.c save_json_to), and as the desktop builder does.
  const std::string game = R"({
  "name": "My Stage",
  "host": "battlefield",
  "music": "temple",
  "light": "day",
  "backgrounds": ["sky", "night"],
  "title_card": true,
  "camera_distance": [80, 200],
  "blast": [-240.00, 240.00, 200.00, -140.00],
  "camera": [-170.00, 170.00, 130.00, -70.00],
  "spawns": [[-60.00, 10.00], [60.00, 10.00], [-20.00, 10.00], [20.00, 10.00]],
  "respawn": [0.00, 80.00],
  "items": [[1.00, 2.00]],
  "shapes": [
    {"kind": "box", "solidity": "solid", "texture": "grass", "x": 0.00, "y": -5.00, "w": 120.00, "h": 10.00, "rot": 0.00, "ledges": true},
    {"kind": "polygon", "solidity": "platform", "texture": "ice", "x": 10.00, "y": 20.00, "points": [[0.00, 0.00], [20.00, 0.00], [10.00, 12.50]], "rot": 0.00, "depth": 40, "z": -5.00, "behaviour": {"type": "spin", "period": 600, "clockwise": true, "pivot": [10.00, 40.00]}},
    {"kind": "circle", "solidity": "deco", "texture": "metal", "x": 1, "y": 2, "w": 5, "h": 5, "rot": -90.50, "tint": [255, 0, 12], "behaviour": {"type": "cannon", "apex": [0, 90], "hold": 20, "flight": 40}}
  ],
  "props": [
    {"kind": "tree", "solid": false, "x": 1.00, "y": 2.00, "scale": 1.50, "rot": 0.00}
  ],
  "objects": [
    {"kind": "item", "item": "bob_omb", "respawn": 10.00, "x": 1.00, "y": 2.00},
    {"kind": "flipper", "x": 1.00, "y": 2.00}
  ]
}
)";
  launcher::stage_check::Stage s;
  CHECK(check(game, &s).empty() && s.name == "My Stage" && s.host == "battlefield" && s.shapes == 3);
  CHECK(check(swap(game, "\"temple\"", "\"temple\", \"light2\": 1")) == "unknown");           // a field nobody knows
  CHECK(check(swap(game, "\"w\": 120.00", "\"w\": 120.00, \"w\": 1")) == "twice");           // the game would read the first, a JSON reader the last
  CHECK(check(swap(game, "My Stage", "My \\u0053tage")) == "letters");
  CHECK(check(swap(game, "My Stage", "shapes")) == "name");                                     // the game looks for that word
  CHECK(check(swap(game, "-5.00", "-5e9")) == "range" && check(swap(game, "-5.00", "NaN")) == "damaged" && check(swap(game, "-5.00", "05")) == "damaged");
  CHECK(check(swap(game, "\"spin\"", "\"rocket\"")) == "unknown" && check(swap(game, "\"hold\": 20", "\"pivot\": [1, 2]")) == "unknown");   // another effect's field
  // Start points for up to six players; lava, water and the ram (the Stage Builder since 1.1.25).
  { const std::string four = "\"shapes\": [", six = "\"spawns\": [[-60, 10], [60, 10], [-20, 10], [20, 10], [-40, 10], [40, 10]],\n  \"shapes\": [";
    const std::string plain = game.find("\"spawns\"") == std::string::npos ? game : game.substr(0, game.find("  \"spawns\"")) + game.substr(game.find('\n', game.find("\"spawns\"")) + 1);
    CHECK(check(swap(plain, four, six)).empty() && check(swap(plain, four, swap(six, "[40, 10]]", "[40, 10], [0, 10]]"))) == "many"); }
  for (const char* k : {"lava", "water", "ram"}) CHECK(check("{\"shapes\": [{\"x\": 1}, {\"x\": 2, \"behaviour\": {\"type\": \"" + std::string(k) + "\", \"period\": 60}}]}").empty());
  CHECK(check("{\"shapes\": [{\"x\": 1, \"behaviour\": {\"type\": \"ram\", \"dir\": \"left\"}}]}").empty() && check("{\"shapes\": [{\"x\": 1, \"behaviour\": {\"type\": \"ram\", \"dir\": \"up\"}}]}") == "unknown" &&
        check("{\"shapes\": [{\"x\": 1, \"behaviour\": {\"type\": \"lava\", \"dir\": \"left\"}}]}") == "unknown");
  CHECK(check(swap(game, "\"host\": \"battlefield\"", "\"host\": \"pokefloats\"")) == "unknown");
  CHECK(check(game + game) == "damaged" && check(game.substr(0, game.size() / 2)) == "damaged" && check("") == "size" && check(std::string(40000, ' ')) == "size");
  { std::string deco = game; for (const char* k : {"\"solidity\": \"solid\"", "\"solidity\": \"platform\""}) deco = swap(deco, k, "\"solidity\": \"deco\""); CHECK(check(deco) == "floor"); }
  { std::string many = "{\"shapes\":["; for (int i = 0; i < 65; ++i) many += std::string(i ? "," : "") + "{\"x\":1}"; CHECK(check(many + "]}") == "many"); }
  { const size_t a = game.find("  \"props\""), b = game.find("  \"objects\""); CHECK(check(swap(game.substr(0, game.find("  \"shapes\"")) + game.substr(a, b - a) + game.substr(game.find("  \"shapes\""), a - game.find("  \"shapes\"")) + game.substr(b), "}\n  ],\n  \"objects\"", "}\n  ],\n  \"objects\"")) == "order"); }
  CHECK(check("MZ\x90 a program, not a stage at all") == "damaged" && check("{\"shapes\":" + std::string(20000, '[')) == "damaged");

  // A picture: the shortest baseline JPEG of 480 x 270 that is laid out as the launcher's own.
  auto seg = [](int m, const std::string& d) { std::string o = "\xFF"; o += char(m); const size_t n = d.size() + 2; o += char(n >> 8); o += char(n & 255); return o + d; };
  const std::string jfif("JFIF\0\1\1\0\0\1\0\1\0\0", 14), table = std::string(1, '\0') + std::string(64, '\1'), code = std::string(1, '\0') + std::string(16, '\1') + std::string(16, '\2'),
      frame("\x08\x01\x0E\x01\xE0\x03\x01\x22\0\x02\x11\x01\x03\x11\x01", 15), scan("\x03\x01\0\x02\x11\x03\x11\0\x3F\0", 10), soi = "\xFF\xD8", eoi = "\xFF\xD9", bits(120, '\x55');
  auto make = [&](const std::string& f, const std::string& more) { return soi + seg(0xE0, jfif) + more + seg(0xDB, table) + seg(0xC0, f) + seg(0xC4, code) + seg(0xDA, scan) + bits + eoi; };
  CHECK(picture(make(frame, "")));
  CHECK(!picture(make(frame, seg(0xE1, "Exif"))) && !picture(make(frame, seg(0xFE, "a comment"))) && !picture(make(frame, "") + "MZ and more"));
  { std::string f = frame; f[2] = '\x0F'; CHECK(!picture(make(f, ""))); f = frame; f[0] = '\x0C'; CHECK(!picture(make(f, ""))); }          // another size, another depth
  CHECK(!picture(soi + bits + eoi) && !picture("<html>" + bits + bits) && !picture("") && !picture(make(frame, "").substr(0, 150)));
  { std::string two = make(frame, ""); two.insert(two.size() - 10, soi); CHECK(!picture(two)); }                                       // a second picture inside
  std::puts("stage check: ok");
  return 0;
}
