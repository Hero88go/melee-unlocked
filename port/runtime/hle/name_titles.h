// A display name is typed by its player. "Quispe Asbel - Moderador" (01-01) read as a moderator of this community:
// such words are left out of a name wherever a real tag (DEV and the others, by account) is not behind it.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace name_titles {

struct Letter { uint32_t fold; size_t at, size; };   // fold: a-z for a letter that reads as one, 0 nothing to see, else itself

inline uint32_t fold(uint32_t c) {
  if (c >= 'A' && c <= 'Z') return c + 32;
  if (c >= 0xFF01 && c <= 0xFF5E) return fold(c - 0xFEE0);                       // full-width
  if (c >= 0x1D400 && c <= 0x1D6A3) { const uint32_t k = (c - 0x1D400) % 52; return 'a' + k % 26; }   // "maths" bold, script, ...
  if ((c >= 0x200B && c <= 0x200F) || c == 0x2060 || c == 0xFEFF || c == 0xAD || (c >= 0x300 && c <= 0x36F)) return 0;
  switch (c) {
    case '0': case 0x43E: case 0x41E: case 0x3BF: case 0x39F: return 'o';
    case '1': case '!': case 0x456: case 0x406: return 'i';
    case '3': case 0x435: case 0x415: case 0x451: case 0x401: return 'e';
    case '4': case '@': case 0x430: case 0x410: return 'a';
    case '5': case '$': return 's';
    case '7': case 0x442: case 0x422: return 't';
    case 0x2019: return '\'';
    case 0x440: case 0x420: return 'p';
    case 0x441: case 0x421: return 'c';
    case 0x43C: case 0x41C: return 'm';
    case 0x501: case 0x500: return 'd';
    case 0xF1: case 0xD1: return 'n';
    case 0xE7: case 0xC7: return 'c';
    default: break;
  }
  const uint32_t l = c >= 0xC0 && c <= 0xDE && c != 0xD7 ? c + 32 : c;
  if (l >= 0xE0 && l <= 0xE5) return 'a';
  if (l >= 0xE8 && l <= 0xEB) return 'e';
  if (l >= 0xEC && l <= 0xEF) return 'i';
  if ((l >= 0xF2 && l <= 0xF6) || l == 0xF8) return 'o';
  if (l >= 0xF9 && l <= 0xFC) return 'u';
  return c;
}
inline std::vector<Letter> letters(const std::string& s) {
  std::vector<Letter> out;
  for (size_t i = 0; i < s.size();) {
    const unsigned char b = (unsigned char)s[i];
    size_t n = b < 0x80 ? 1 : b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;
    if (i + n > s.size()) n = 1;
    uint32_t c = n == 1 ? b : n == 2 ? b & 0x1F : n == 3 ? b & 0x0F : b & 0x07;
    for (size_t k = 1; k < n; ++k) c = c << 6 | ((unsigned char)s[i + k] & 0x3F);
    out.push_back({fold(c), i, n}); i += n;
  }
  return out;
}
inline bool is_letter(uint32_t c) { return (c >= 'a' && c <= 'z') || c == '\'' || (c >= 0x80 && c != 0xB7 && c != 0x2022 && !(c >= 0x2010 && c <= 0x2018) && !(c >= 0x3008 && c <= 0x3011)); }   // (not a dot, dash or bracket of other alphabets)
inline bool listed(const std::string& w, const char* const* list) { for (; *list; ++list) if (w == *list) return true; return false; }

// A title wherever it stands in the name; the short ones only set apart ("X - Dev", "[DEV] X"), last, or alone (not Dev: a first name).
inline const char* const kTitles[] = {"moderator", "moderators", "moderador", "moderadora", "moderadores", "moderateur", "moderatrice", "moderatore",
  "admin", "admins", "administrator", "administrador", "administradora", "administrateur", "staff", "sysadmin", "developer", "desarrollador",
  "desarrolladora", "desenvolvedor", nullptr};
inline const char* const kShort[] = {"mod", "mods", "dev", "devs", "owner", "dueno", "official", "oficial", "support", "soporte", "suporte", nullptr};
inline const char* const kOther[] = {"\xD0\xBC\xD0\xBE\xD0\xB4\xD0\xB5\xD1\x80\xD0\xB0\xD1\x82\xD0\xBE\xD1\x80", "\xD0\x9C\xD0\xBE\xD0\xB4\xD0\xB5\xD1\x80\xD0\xB0\xD1\x82\xD0\xBE\xD1\x80",   // moderator, Russian
  "\xD0\xB0\xD0\xB4\xD0\xBC\xD0\xB8\xD0\xBD", "\xD0\x90\xD0\xB4\xD0\xBC\xD0\xB8\xD0\xBD",                                       // admin, Russian
  "\xE3\x83\xA2\xE3\x83\x87\xE3\x83\xAC\xE3\x83\xBC\xE3\x82\xBF\xE3\x83\xBC", "\xE7\xAE\xA1\xE7\x90\x86\xE4\xBA\xBA",             // moderator, manager, Japanese
  "\xE7\xAE\xA1\xE7\x90\x86\xE5\x91\x98", "\xE7\xAE\xA1\xE7\x90\x86\xE5\x93\xA1", "\xEA\xB4\x80\xEB\xA6\xAC\xEC\x9E\x90", nullptr};   // manager, Chinese and Korean

// The name without them; `instead` (the account's own name) when nothing is left. A name with no title comes back as it was.
inline std::string without(const std::string& name, const std::string& instead = {}) {
  std::string s = name; bool cut = false;
  for (const char* const* o = kOther; *o; ++o)
    for (size_t at; (at = s.find(*o)) != std::string::npos; cut = true) s.erase(at, std::string(*o).size());
  const std::vector<Letter> l = letters(s);
  struct Word { size_t from, to; std::string text; };
  std::vector<Word> words;
  for (size_t i = 0; i < l.size();) {
    if (!is_letter(l[i].fold)) { ++i; continue; }
    Word w{i, i, {}};
    for (; i < l.size() && (is_letter(l[i].fold) || l[i].fold == 0); ++i) if (l[i].fold) w.text += l[i].fold < 0x80 ? (char)l[i].fold : '?';
    w.to = i; words.push_back(w);
  }
  auto apart = [&](const Word& w) {   // something other than a space between it and its neighbour, on either side
    size_t a = w.from; while (a > 0 && l[a - 1].fold == ' ') --a;
    size_t b = w.to; while (b < l.size() && l[b].fold == ' ') ++b;
    return (a > 0 && !is_letter(l[a - 1].fold)) || (b < l.size() && !is_letter(l[b].fold));
  };
  std::vector<bool> drop(l.size(), false);
  for (size_t k = 0; k < words.size(); ++k) {
    const Word& w = words[k];
    if (!listed(w.text, kTitles) && !(listed(w.text, kShort) && (words.size() == 1 ? w.text != "dev" : apart(w) || k + 1 == words.size()))) continue;
    for (size_t i = w.from; i < w.to; ++i) drop[i] = true;
    cut = true;
  }
  if (!cut) return name;
  std::string out; bool open = false, letter = false;
  auto joins = [](const std::string& c) { return c == " " || c == "-" || c == "|" || c == "_" || c == "." || c == ":" || c == "/" || c == "~" || c == "," || c == "*" || c == "#" ||
                                                 c == "(" || c == "[" || c == "{" || c == "<" || c == ")" || c == "]" || c == "}" || c == ">" || c == "\xC2\xB7" || c == "\xE2\x80\xA2"; };
  std::vector<std::string> kept;
  for (size_t i = 0; i < l.size(); ++i) if (!drop[i]) kept.push_back(s.substr(l[i].at, l[i].size));
  while (!kept.empty() && joins(kept.back())) kept.pop_back();
  size_t first = 0; while (first < kept.size() && joins(kept[first])) ++first;
  for (size_t i = first; i < kept.size(); ++i) {   // what stood around a word in the middle becomes one space
    if (!joins(kept[i])) { if (open && !out.empty()) out += ' '; open = false; out += kept[i]; letter = true; continue; }
    size_t e = i; while (e < kept.size() && joins(kept[e])) ++e;
    if (e - i == 1) out += kept[i]; else open = true;
    i = e - 1;
  }
  if (letter) return out;
  if (instead.empty() || instead == name) return "Player";
  return without(instead);
}

}  // namespace name_titles
