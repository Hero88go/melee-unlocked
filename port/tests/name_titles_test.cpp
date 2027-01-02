#include <cstdio>
#include "name_titles.h"
static int bad = 0;
static void is(const char* in, const char* want, const char* user = "") {
  const std::string got = name_titles::without(in, user);
  if (got != want) { std::printf("FAIL \"%s\" -> \"%s\", wanted \"%s\"\n", in, got.c_str(), want); ++bad; }
}
int main() {
  is("Quispe Asbel - Moderador", "Quispe Asbel");
  is("[MOD] Carlos", "Carlos"); is("Carlos (Dev)", "Carlos"); is("Carlos | admin", "Carlos"); is("Carlos Mod", "Carlos"); is("MODERATOR Bob", "Bob");
  is("M0der\xD0\xB0tor Bob", "Bob"); is("Bob \xE2\x80\xA2 St\xC3\xA4" "ff", "Bob"); is("\xEF\xBC\xAD\xEF\xBC\xAF\xEF\xBC\xA4 | Bob", "Bob");
  is("Bob_Admin", "Bob"); is("Ana - Mod - ES", "Ana ES"); is("Mod\xE2\x80\x8B" "erator Bob", "Bob");
  is("\xD0\x98\xD0\xB2\xD0\xB0\xD0\xBD \xD0\xBC\xD0\xBE\xD0\xB4\xD0\xB5\xD1\x80\xD0\xB0\xD1\x82\xD0\xBE\xD1\x80", "\xD0\x98\xD0\xB2\xD0\xB0\xD0\xBD");
  is("MOD", "carlos7", "carlos7"); is("[Owner]", "carlos7", "carlos7"); is("Oficial", "ofi", "ofi"); is("Dev", "Dev", "dev-fan");
  is("Moderator", "quispe99", "quispe99"); is("Admin", "Player"); is("Moderator", "Player", "moderator");
  // Names that are only names.
  for (const char* n : {"Dev", "Dev Patel", "Devin", "Modesto", "Modern Fox", "Adminton", "hero88go", "Mango", "Supporter", "PGP - main", "a_b.c", "D-Pad", "Mr. Mod3rn", "Moddy", "Sta\xC3\xA7y",
                        "\xE3\x82\xBD\xE3\x83\x8B\xE3\x83\x83\xE3\x82\xAF", "Owner's Box", "x", "", "Steve (NJ)", "100% Modded"}) is(n, n);
  std::printf(bad ? "name_titles: %d wrong\n" : "name_titles: ok\n", bad); return bad != 0;
}
