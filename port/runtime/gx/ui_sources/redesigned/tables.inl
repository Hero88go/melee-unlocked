// Canonical Melee fighter, stage and menu tables shared by the Redesigned UI surfaces.
// SPDX-License-Identifier: GPL-2.0-or-later
// Included by theme.h inside namespace gx::redesigned::theme.

// ---- Canonical Melee series identifiers & metadata ----
enum class SeriesId : uint8_t {
  Smash = 0,
  Mario,
  DonkeyKong,
  Zelda,
  Metroid,
  Yoshi,
  Kirby,
  StarFox,
  Pokemon,
  FZero,
  EarthBound,
  IceClimber,
  GameAndWatch,
  FireEmblem,
};

// ---- Colour-Blind Safe Port Palette (DIRECTION 6.13, Okabe-Ito adapted for ink-900 / void text) ----
// Runtime toggle shared across HUD, Pause, Select, Results, and Toasts (draw-thread state).
inline bool& colorblind_ports_storage() {
  static bool enabled = false;
  return enabled;
}
inline void set_colorblind_ports(bool enabled) {
  colorblind_ports_storage() = enabled;
}
inline bool colorblind_ports() {
  return colorblind_ports_storage();
}

// H27 (DIRECTION 6.10): true when the active graphics backend cannot draw Melee's off-screen
// magnifier lens picture (e.g. Vulkan), telling hud.inl to fill the ring with an ink-900 disc
// and a 68u sharp-bilinear stock icon so a ring around bare stage is never shown.
inline bool& backend_lens_fallback_storage() {
  static bool fallback = false;
  return fallback;
}
inline void set_backend_lens_fallback(bool fallback) {
  backend_lens_fallback_storage() = fallback;
}
inline bool backend_lens_fallback() {
  return backend_lens_fallback_storage();
}

// Port / team voice RGB lookup supporting both default Main Stage and Colour-Blind Safe palettes.
// Teams: 0=Red/P1, 1=Blue/P2, 2=Green/P4. A CPU outside teams uses neutral slate (index 4).
inline uint32_t port_rgb_for_palette(int port, int team, bool is_cpu, bool deep, bool colorblind) {
  static constexpr uint32_t kDefaultBright[5] = {0xFF4757, 0x3F8CFF, 0xFFC53D, 0x35D07F, 0x9BA3BD};
  static constexpr uint32_t kDefaultDeep[5]   = {0xB3152A, 0x1549B8, 0xA66F00, 0x0F7A45, 0x4A5068};
  // Okabe-Ito high-contrast CVD-safe voices: Vermilion, Sky Cyan, Warm Yellow, Vivid Magenta, Slate.
  static constexpr uint32_t kCbBright[5]      = {0xFF7A2F, 0x56B4E9, 0xF0E442, 0xE879C6, 0x9BA3BD};
  static constexpr uint32_t kCbDeep[5]        = {0xA84208, 0x1A6494, 0x9C920E, 0x8E2E72, 0x4A5068};
  int idx = 4;
  if (team >= 0) idx = team == 0 ? 0 : team == 1 ? 1 : team == 2 ? 3 : 4;
  else if (!is_cpu && port >= 0 && port < 4) idx = port;
  const uint32_t* table = colorblind ? (deep ? kCbDeep : kCbBright) : (deep ? kDefaultDeep : kDefaultBright);
  return table[idx];
}

inline ImU32 port_bright_for(int port, int team = -1, bool is_cpu = false, float a = 1.0f,
                             bool colorblind = colorblind_ports()) {
  return hex(port_rgb_for_palette(port, team, is_cpu, false, colorblind), a);
}
inline ImU32 port_deep_for(int port, int team = -1, bool is_cpu = false, float a = 1.0f,
                           bool colorblind = colorblind_ports()) {
  return hex(port_rgb_for_palette(port, team, is_cpu, true, colorblind), a);
}

// ---- Canonical Melee fighter metadata (indexed by External CharacterKind 0..25) ----
struct FighterInfo {
  const char* upper_name;
  const char* line1;
  const char* line2;
  const char* abbr;
  uint8_t r, g, b;         // signature atmospheric / emblem hue
  uint8_t css_icon;        // vanilla CSSIcon index (0..25)
  const char* series_name; // uppercase franchise eyebrow (e.g. "STAR FOX")
  SeriesId series_id;      // franchise identifier for procedural vector emblems
};

inline const FighterInfo& fighter_info(int ckind) {
  static const FighterInfo kUnknown = {
    "RANDOM", "RANDOM", "", "?", 120, 134, 156, 25, "SUPER SMASH BROS.", SeriesId::Smash
  };
  // Indexed by Melee external CharacterKind (CKind_*: 0..25)
  static const FighterInfo kTable[26] = {
    {"CAPTAIN FALCON",   "CAPTAIN",  "FALCON",   "CF", 198,  58,  64,  7, "F-ZERO",              SeriesId::FZero},        // 0
    {"DONKEY KONG",      "DONKEY",   "KONG",     "DK", 168,  98,  48,  6, "DONKEY KONG",         SeriesId::DonkeyKong},   // 1
    {"FOX",              "FOX",      "",         "FX",  74, 152, 224, 10, "STAR FOX",            SeriesId::StarFox},      // 2
    {"MR. GAME & WATCH", "MR. GAME", "& WATCH",  "GW", 104, 114, 132, 22, "GAME & WATCH",        SeriesId::GameAndWatch}, // 3
    {"KIRBY",            "KIRBY",    "",         "KB", 236, 128, 172, 13, "KIRBY",               SeriesId::Kirby},        // 4
    {"BOWSER",           "BOWSER",   "",         "BW",  96, 158,  74,  3, "SUPER MARIO",         SeriesId::Mario},        // 5
    {"LINK",             "LINK",     "",         "LK",  62, 168,  96, 16, "THE LEGEND OF ZELDA", SeriesId::Zelda},        // 6
    {"LUIGI",            "LUIGI",    "",         "LG",  54, 188,  88,  2, "SUPER MARIO",         SeriesId::Mario},        // 7
    {"MARIO",            "MARIO",    "",         "MR", 224,  54,  62,  1, "SUPER MARIO",         SeriesId::Mario},        // 8
    {"MARTH",            "MARTH",    "",         "MT",  64, 122, 226, 23, "FIRE EMBLEM",         SeriesId::FireEmblem},   // 9
    {"MEWTWO",           "MEWTWO",   "",         "M2", 158, 102, 220, 21, "POKEMON",             SeriesId::Pokemon},      // 10
    {"NESS",             "NESS",     "",         "NS", 220,  72,  84, 11, "EARTHBOUND",          SeriesId::EarthBound},   // 11
    {"PEACH",            "PEACH",    "",         "PC", 238, 138, 190,  4, "SUPER MARIO",         SeriesId::Mario},        // 12
    {"PIKACHU",          "PIKACHU",  "",         "PK", 244, 202,  48, 19, "POKEMON",             SeriesId::Pokemon},      // 13
    {"ICE CLIMBERS",     "ICE",      "CLIMBERS", "IC",  92, 184, 238, 12, "ICE CLIMBER",         SeriesId::IceClimber},   // 14
    {"JIGGLYPUFF",       "JIGGLY",   "PUFF",     "JP", 242, 156, 200, 20, "POKEMON",             SeriesId::Pokemon},      // 15
    {"SAMUS",            "SAMUS",    "",         "SM", 228, 108,  48, 14, "METROID",             SeriesId::Metroid},      // 16
    {"YOSHI",            "YOSHI",    "",         "YS",  92, 198,  76,  5, "YOSHI",               SeriesId::Yoshi},        // 17
    {"ZELDA",            "ZELDA",    "",         "ZD", 186,  92, 204, 15, "THE LEGEND OF ZELDA", SeriesId::Zelda},        // 18
    {"SHEIK",            "SHEIK",    "",         "SK",  92, 132, 224, 15, "THE LEGEND OF ZELDA", SeriesId::Zelda},        // 19
    {"FALCO",            "FALCO",    "",         "FL",  72, 140, 228,  9, "STAR FOX",            SeriesId::StarFox},      // 20
    {"YOUNG LINK",       "YOUNG",    "LINK",     "YL",  82, 186,  98, 17, "THE LEGEND OF ZELDA", SeriesId::Zelda},        // 21
    {"DR. MARIO",        "DR.",      "MARIO",    "DM", 188, 200, 216,  0, "SUPER MARIO",         SeriesId::Mario},        // 22
    {"ROY",              "ROY",      "",         "RY", 224,  74,  52, 24, "FIRE EMBLEM",         SeriesId::FireEmblem},   // 23
    {"PICHU",            "PICHU",    "",         "PU", 246, 216,  86, 18, "POKEMON",             SeriesId::Pokemon},      // 24
    {"GANONDORF",        "GANON",    "DORF",     "GN", 142,  72, 160,  8, "THE LEGEND OF ZELDA", SeriesId::Zelda},        // 25
  };
  if (ckind >= 0 && ckind < 26) return kTable[ckind];
  return kUnknown;
}

inline ImU32 fighter_aura_color(int ckind, float a = 1.0f) {
  const auto& fi = fighter_info(ckind);
  return rgba(fi.r, fi.g, fi.b, a);
}

// Default costume counts per Melee external CharacterKind (fallback when snapshot costume_count == 0).
inline int default_costume_count(int ckind) {
  static const uint8_t kCounts[26] = {
    6, 5, 4, 4, 6, 4, 5, 4, 5, 5,
    4, 4, 5, 4, 4, 5, 5, 6, 5, 5,
    4, 5, 5, 5, 4, 5
  };
  return (ckind >= 0 && ckind < 26) ? (int)kCounts[ckind] : 4;
}

// Subtle costume color swatches for CSS costume pips (0=neutral, 1=red, 2=blue, 3=green, 4=gold, 5=violet).
inline ImU32 fighter_costume_swatch(int ckind, int costume, float a = 0.85f) {
  if (costume == 0) return fighter_aura_color(ckind, a);
  static const uint8_t kSwatches[6][3] = {
    {220, 228, 240},
    {228,  72,  82},
    { 64, 152, 240},
    { 66, 202, 124},
    {242, 198,  68},
    {184, 118, 232}
  };
  const int idx = std::clamp(costume, 0, 5);
  return rgba(kSwatches[idx][0], kSwatches[idx][1], kSwatches[idx][2], a);
}

// Map vanilla CSSIcon index (0..25) to external CharacterKind (0..25, or -1 for Random)
inline int css_icon_to_ckind(int icon_idx) {
  static const int8_t map[26] = {
    22, 8, 7, 5, 12, 17, 1, 0, 25,
    20, 2, 11, 14, 4, 16, 18, 6, 21,
    24, 13, 15, 10, 3, 9, 23, -1
  };
  return (icon_idx >= 0 && icon_idx < 26) ? map[icon_idx] : -1;
}

// ---- Canonical Melee stage metadata (indexed by mnStageSel_803F06D0[0..29]) ----
struct StageInfo {
  const char* name;
  const char* short_name;
  uint8_t r1, g1, b1;
  uint8_t r2, g2, b2;
  uint8_t stkind;
};

inline const StageInfo& stage_info_by_icon(int icon_idx) {
  static const StageInfo kRandom = {"RANDOM STAGE", "RANDOM", 34, 44, 62, 14, 20, 32, 0};
  static const StageInfo kTable[30] = {
    {"PRINCESS PEACH'S CASTLE", "PEACH'S CASTLE",   78, 132, 198,  32,  58,  98, 0x04}, // 0
    {"RAINBOW CRUISE",          "RAINBOW CRUISE",  112, 152, 224,  48,  76, 136, 0x0B}, // 1
    {"KONGO JUNGLE",            "KONGO JUNGLE",     56, 138,  86,  24,  62,  42, 0x05}, // 2
    {"JUNGLE JAPES",            "JUNGLE JAPES",     48, 124,  78,  20,  54,  38, 0x0C}, // 3
    {"GREAT BAY",               "GREAT BAY",        46, 134, 186,  20,  58,  92, 0x0D}, // 4
    {"HYRULE TEMPLE",           "TEMPLE",          116, 142, 188,  44,  62,  86, 0x0E}, // 5
    {"YOSHI'S STORY",           "YOSHI'S STORY",   106, 178,  92,  44,  92,  52, 0x08}, // 6
    {"YOSHI'S ISLAND",          "YOSHI'S ISLAND",   92, 164, 118,  38,  84,  58, 0x10}, // 7
    {"FOUNTAIN OF DREAMS",      "FOUNTAIN",         86,  72, 178,  24,  28,  76, 0x02}, // 8
    {"GREEN GREENS",            "GREEN GREENS",     72, 168,  96,  28,  76,  44, 0x11}, // 9
    {"CORNERIA",                "CORNERIA",         66,  94, 148,  26,  38,  68, 0x07}, // 10
    {"VENOM",                   "VENOM",           148,  98,  58,  62,  38,  24, 0x16}, // 11
    {"BRINSTAR",                "BRINSTAR",        162,  76,  52,  66,  28,  22, 0x06}, // 12
    {"BRINSTAR DEPTHS",         "BRINSTAR DEPTHS", 128,  54,  68,  48,  22,  30, 0x0F}, // 13
    {"ONETT",                   "ONETT",            94, 128, 176,  38,  56,  86, 0x09}, // 14
    {"FOURSIDE",                "FOURSIDE",         52,  66, 124,  18,  24,  52, 0x12}, // 15
    {"MUTE CITY",               "MUTE CITY",        68,  84, 168,  28,  32,  76, 0x0A}, // 16
    {"BIG BLUE",                "BIG BLUE",         48, 118, 198,  18,  48,  96, 0x18}, // 17
    {"POKEMON STADIUM",         "POKEMON STADIUM",  82, 116, 152,  32,  48,  72, 0x03}, // 18
    {"POKE FLOATS",             "POKE FLOATS",     116, 144, 196,  48,  66, 108, 0x17}, // 19
    {"MUSHROOM KINGDOM",        "MUSHROOM K. I",    86, 148, 198,  38,  72, 108, 0x13}, // 20
    {"MUSHROOM KINGDOM II",     "MUSHROOM K. II",   98, 154, 174,  44,  74,  92, 0x14}, // 21
    {"ICICLE MOUNTAIN",         "ICICLE MTN",      106, 162, 208,  42,  76, 112, 0x19}, // 22
    {"FLAT ZONE",               "FLAT ZONE",       112, 124, 108,  48,  54,  46, 0x1B}, // 23
    {"BATTLEFIELD",             "BATTLEFIELD",      52,  72, 128,  16,  24,  48, 0x1F}, // 24
    {"FINAL DESTINATION",       "FINAL DEST.",     134,  42, 158,  26,  14,  54, 0x20}, // 25
    {"DREAM LAND N64",          "DREAM LAND",       84, 158, 124,  34,  78,  66, 0x1C}, // 26
    {"YOSHI'S ISLAND N64",      "YOSHI N64",        92, 166,  98,  36,  82,  48, 0x1D}, // 27
    {"KONGO JUNGLE N64",        "KONGO N64",        64, 132,  82,  26,  58,  38, 0x1E}, // 28
    {"RANDOM STAGE",            "RANDOM",           44,  58,  82,  16,  22,  34, 0x00}, // 29
  };
  if (icon_idx >= 0 && icon_idx < 30) return kTable[icon_idx];
  return kRandom;
}

// ---- Canonical Melee Menu Definitions (indexed by Melee MenuKind) ----
struct MenuDef {
  const char* heading;
  int count;
  const char* items[8];
  const char* descs[8];
};

inline const MenuDef* menu_def(int menu_kind, int online_page) {
  static const MenuDef kMain = {
    "MAIN MENU", 5,
    {"1-P MODE", "VS. MODE", "TROPHIES", "OPTIONS", "DATA"},
    {
      "Play Single-Player modes, Training, or Online Play.",
      "Battle locally in Melee, Tournament, or Special Melee.",
      "Browse your trophy collection and lottery.",
      "Adjust audio, screen, rumble, language, and PC Settings.",
      "View snapshots, archives, sound test, and VS. records."
    }
  };
  static const MenuDef k1P = {
    "1-P MODE", 5,
    {"REGULAR MATCH", "EVENT MATCH", "ONLINE PLAY", "STADIUM", "TRAINING"},
    {
      "Play Classic, Adventure, or All-Star single-player campaigns.",
      "Take on themed challenges and event battles.",
      "Play online with YouGame and Slippi rollback netplay.",
      "Compete in Target Test, Home-Run Contest, and Multi-Man Melee.",
      "Practice combos, movement, and setups freely."
    }
  };
  static const MenuDef kReg = {
    "REGULAR MATCH", 3,
    {"CLASSIC", "ADVENTURE", "ALL-STAR"},
    {
      "Fight through randomized stages and face Master Hand.",
      "Journey across themed Nintendo worlds.",
      "Battle every fighter in the roster on one life."
    }
  };
  static const MenuDef kVs = {
    "VS. MODE", 5,
    {"MELEE", "TOURNAMENT MELEE", "SPECIAL MELEE", "CUSTOM RULES", "NAME ENTRY"},
    {
      "Standard multiplayer Smash battle with custom rules.",
      "Bracket tournament play for up to 64 entrants.",
      "Play Camera, Stamina, Super Sudden Death, Giant, and more.",
      "Configure stock count, time limit, items, and stage select.",
      "Create and manage player name tags."
    }
  };
  // Matches live YouGame page (5 rows; overridden dynamically by snap.menu_row_labels when set)
  static const MenuDef kOnlineYouGame = {
    "ONLINE PLAY", 5,
    {"YOUGAME RANKED", "YOUGAME UNRANKED", "YOUGAME DOUBLES", "YOUGAME FRIENDS", "SQUAD STRIKE"},
    {
      "Competitive ranked sets with matchmaking rating (Left/Right toggles Doubles).",
      "Quick rollback matchmaking (Left/Right switches YouGame / Both / Slippi).",
      "2v2 doubles rollback netplay with YouGame matchmaking.",
      "Join or host a lobby with friends.",
      "4-fighter elimination sets against online opponents."
    }
  };
  static const MenuDef kOnlineSlippi = {
    "SLIPPI ONLINE", 4,
    {"SLIPPI DIRECT", "SLIPPI UNRANKED", "SLIPPI TEAMS", "SLIPPI PARTY"},
    {
      "Connect directly to a specific opponent by connect code.",
      "Play Slippi unranked rollback matches (Left/Right switches service).",
      "2v2 doubles rollback netplay on Slippi.",
      "Create or join a Slippi party lobby."
    }
  };
  static const MenuDef kStadium = {
    "STADIUM", 3,
    {"TARGET TEST", "HOME-RUN CONTEST", "MULTI-MAN MELEE"},
    {
      "Break all 10 targets as fast as possible.",
      "Launch the Sandbag as far as you can in 10 seconds.",
      "Survive waves of Wire Frames in Endless, 100-Man, or Cruel Melee."
    }
  };
  static const MenuDef kSpecial = {
    "SPECIAL MELEE", 8,
    {"CAMERA MODE", "STAMINA MODE", "SUPER SUDDEN DEATH", "GIANT MELEE",
     "TINY MELEE", "INVISIBLE MELEE", "FIXED-CAMERA", "SINGLE-BUTTON"},
    {
      "Pause freely and take snapshots during battles.",
      "Fight with HP bars instead of knockback percents.",
      "Every fighter starts at 300% damage.",
      "All fighters are permanently giant sized.",
      "All fighters are permanently tiny sized.",
      "All fighters turn completely invisible.",
      "Battle with a locked wide stage camera.",
      "Play using only the A button and control stick."
    }
  };
  static const MenuDef kToy = {
    "TROPHIES", 4,
    {"GALLERY", "LOTTERY", "", "COLLECTION"},
    {
      "Inspect unlocked trophies up close.",
      "Spend coins to unlock new trophies.",
      "",
      "Browse trophies sorted by series and category."
    }
  };
  static const MenuDef kSettings = {
    "OPTIONS", 6,
    {"RUMBLE", "SOUND", "SCREEN DISPLAY", "PC SETTINGS", "LANGUAGE", "ERASE DATA"},
    {
      "Toggle controller vibration per port.",
      "Configure music/SFX balance and mono/stereo audio.",
      "Adjust screen offset and deflicker.",
      "Open Melee Unlocked graphics, audio, controller, and UI settings.",
      "Switch between English and Japanese text.",
      "Reset save data on Memory Card Slot A."
    }
  };
  static const MenuDef kData = {
    "DATA", 5,
    {"SNAPSHOTS", "ARCHIVES", "SOUND TEST", "VS. RECORDS", "SPECIAL MOVIE"},
    {
      "Browse saved camera mode photographs.",
      "View notices, milestones, and unlocked fighters.",
      "Listen to Melee music tracks and sound effects.",
      "Inspect match history, KO counts, and fighter stats.",
      "Watch unlocked movies and credits."
    }
  };

  switch (menu_kind) {
    case 0: return &kMain;
    case 1: return &k1P;
    case 2: return &kVs;
    case 3: return &kToy;
    case 4: return &kSettings;
    case 5: return &kData;
    case 6: return &kReg;
    case 8: return (online_page == 1) ? &kOnlineSlippi : &kOnlineYouGame;
    case 9: return &kStadium;
    case 12: return &kSpecial;
    default: return nullptr;
  }
}
