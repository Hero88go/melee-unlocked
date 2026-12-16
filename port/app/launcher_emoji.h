// The chat's emoji (owner 12-15: "chat is missing some emojis like wave and crossed hands"): the picker's set, each
// with the name Discord gives it, so ":wave:" typed in any box is sent as the emoji itself. Only emoji the Windows 10
// emoji font draws (Emoji 12 and older): newer ones show as empty boxes there.
#pragma once
#include <cctype>
#include <cstring>
#include <cwchar>
#include <string>

namespace launcher::emoji {

struct Entry { const char* name; const wchar_t* glyph; };

inline constexpr Entry kAll[] = {
  // faces
  {"joy", L"\U0001F602"}, {"rofl", L"\U0001F923"}, {"sob", L"\U0001F62D"}, {"sweat_smile", L"\U0001F605"},
  {"smile", L"\U0001F604"}, {"grin", L"\U0001F601"}, {"laughing", L"\U0001F606"}, {"slight_smile", L"\U0001F642"},
  {"wink", L"\U0001F609"}, {"blush", L"\U0001F60A"}, {"innocent", L"\U0001F607"}, {"heart_eyes", L"\U0001F60D"},
  {"star_struck", L"\U0001F929"}, {"kissing_heart", L"\U0001F618"}, {"yum", L"\U0001F60B"}, {"stuck_out_tongue", L"\U0001F61B"},
  {"zany_face", L"\U0001F92A"}, {"sunglasses", L"\U0001F60E"}, {"nerd", L"\U0001F913"}, {"partying_face", L"\U0001F973"},
  {"smirk", L"\U0001F60F"}, {"unamused", L"\U0001F612"}, {"rolling_eyes", L"\U0001F644"}, {"thinking", L"\U0001F914"},
  {"face_with_monocle", L"\U0001F9D0"}, {"neutral_face", L"\U0001F610"}, {"expressionless", L"\U0001F611"}, {"no_mouth", L"\U0001F636"},
  {"grimacing", L"\U0001F62C"}, {"relieved", L"\U0001F60C"}, {"pensive", L"\U0001F614"}, {"sleepy", L"\U0001F62A"},
  {"sleeping", L"\U0001F634"}, {"mask", L"\U0001F637"}, {"nauseated_face", L"\U0001F922"}, {"hot_face", L"\U0001F975"},
  {"cold_face", L"\U0001F976"}, {"woozy_face", L"\U0001F974"}, {"dizzy_face", L"\U0001F635"}, {"exploding_head", L"\U0001F92F"},
  {"cowboy", L"\U0001F920"}, {"confused", L"\U0001F615"}, {"worried", L"\U0001F61F"}, {"slight_frown", L"\U0001F641"},
  {"open_mouth", L"\U0001F62E"}, {"astonished", L"\U0001F632"}, {"flushed", L"\U0001F633"}, {"pleading_face", L"\U0001F97A"},
  {"fearful", L"\U0001F628"}, {"cold_sweat", L"\U0001F630"}, {"cry", L"\U0001F622"}, {"scream", L"\U0001F631"},
  {"confounded", L"\U0001F616"}, {"weary", L"\U0001F629"}, {"tired_face", L"\U0001F62B"}, {"yawning_face", L"\U0001F971"},
  {"triumph", L"\U0001F624"}, {"rage", L"\U0001F621"}, {"angry", L"\U0001F620"}, {"face_with_symbols_over_mouth", L"\U0001F92C"},
  {"smiling_imp", L"\U0001F608"}, {"skull", L"\U0001F480"}, {"poop", L"\U0001F4A9"}, {"clown", L"\U0001F921"},
  {"ghost", L"\U0001F47B"}, {"alien", L"\U0001F47D"}, {"robot", L"\U0001F916"}, {"shushing_face", L"\U0001F92B"},
  {"hand_over_mouth", L"\U0001F92D"}, {"lying_face", L"\U0001F925"}, {"money_mouth", L"\U0001F911"}, {"upside_down", L"\U0001F643"},
  // hands and people
  {"wave", L"\U0001F44B"}, {"raised_back_of_hand", L"\U0001F91A"}, {"raised_hand", L"✋"}, {"vulcan", L"\U0001F596"},
  {"ok_hand", L"\U0001F44C"}, {"pinching_hand", L"\U0001F90F"}, {"v", L"✌️"}, {"fingers_crossed", L"\U0001F91E"},
  {"love_you_gesture", L"\U0001F91F"}, {"metal", L"\U0001F918"}, {"call_me", L"\U0001F919"}, {"point_left", L"\U0001F448"},
  {"point_right", L"\U0001F449"}, {"point_up", L"\U0001F446"}, {"point_down", L"\U0001F447"}, {"middle_finger", L"\U0001F595"},
  {"thumbsup", L"\U0001F44D"}, {"thumbsdown", L"\U0001F44E"}, {"fist", L"✊"}, {"punch", L"\U0001F44A"},
  {"left_facing_fist", L"\U0001F91B"}, {"right_facing_fist", L"\U0001F91C"}, {"clap", L"\U0001F44F"}, {"raised_hands", L"\U0001F64C"},
  {"open_hands", L"\U0001F450"}, {"palms_up_together", L"\U0001F932"}, {"handshake", L"\U0001F91D"}, {"pray", L"\U0001F64F"},
  {"writing_hand", L"✍️"}, {"nail_care", L"\U0001F485"}, {"muscle", L"\U0001F4AA"}, {"brain", L"\U0001F9E0"},
  {"eyes", L"\U0001F440"}, {"eye", L"\U0001F441️"}, {"tongue", L"\U0001F445"}, {"lips", L"\U0001F444"},
  {"facepalm", L"\U0001F926"}, {"shrug", L"\U0001F937"}, {"person_bowing", L"\U0001F647"}, {"raising_hand", L"\U0001F64B"},
  {"crossed_arms", L"\U0001F645"}, {"ok_gesture", L"\U0001F646"}, {"tipping_hand", L"\U0001F481"}, {"dancer", L"\U0001F483"},
  {"man_dancing", L"\U0001F57A"}, {"runner", L"\U0001F3C3"}, {"person_running", L"\U0001F3C3"}, {"zombie", L"\U0001F9DF"},
  // hearts and symbols
  {"heart", L"❤️"}, {"orange_heart", L"\U0001F9E1"}, {"yellow_heart", L"\U0001F49B"}, {"green_heart", L"\U0001F49A"},
  {"blue_heart", L"\U0001F499"}, {"purple_heart", L"\U0001F49C"}, {"black_heart", L"\U0001F5A4"}, {"white_heart", L"\U0001F90D"},
  {"broken_heart", L"\U0001F494"}, {"two_hearts", L"\U0001F495"}, {"sparkling_heart", L"\U0001F496"}, {"heart_exclamation", L"❣️"},
  {"100", L"\U0001F4AF"}, {"fire", L"\U0001F525"}, {"sparkles", L"✨"}, {"star", L"⭐"},
  {"zap", L"⚡"}, {"boom", L"\U0001F4A5"}, {"sweat_drops", L"\U0001F4A6"}, {"dash", L"\U0001F4A8"},
  {"zzz", L"\U0001F4A4"}, {"anger", L"\U0001F4A2"}, {"speech_balloon", L"\U0001F4AC"}, {"thought_balloon", L"\U0001F4AD"},
  {"white_check_mark", L"✅"}, {"x", L"❌"}, {"warning", L"⚠️"}, {"no_entry", L"⛔"},
  {"question", L"❓"}, {"exclamation", L"❗"}, {"interrobang", L"⁉️"}, {"bangbang", L"‼️"},
  {"arrow_up", L"⬆️"}, {"arrow_down", L"⬇️"}, {"arrow_left", L"⬅️"}, {"arrow_right", L"➡️"},
  {"recycle", L"♻️"}, {"infinity", L"♾️"}, {"red_circle", L"\U0001F534"}, {"green_circle", L"\U0001F7E2"},
  // things
  {"tada", L"\U0001F389"}, {"confetti_ball", L"\U0001F38A"}, {"trophy", L"\U0001F3C6"}, {"first_place", L"\U0001F947"},
  {"second_place", L"\U0001F948"}, {"third_place", L"\U0001F949"}, {"medal", L"\U0001F3C5"}, {"crown", L"\U0001F451"},
  {"gem", L"\U0001F48E"}, {"moneybag", L"\U0001F4B0"}, {"video_game", L"\U0001F3AE"}, {"joystick", L"\U0001F579️"},
  {"dart", L"\U0001F3AF"}, {"game_die", L"\U0001F3B2"}, {"crossed_swords", L"⚔️"}, {"shield", L"\U0001F6E1️"},
  {"bomb", L"\U0001F4A3"}, {"hammer", L"\U0001F528"}, {"wrench", L"\U0001F527"}, {"gear", L"⚙️"},
  {"bulb", L"\U0001F4A1"}, {"computer", L"\U0001F4BB"}, {"keyboard", L"⌨️"}, {"mouse_three_button", L"\U0001F5B1️"},
  {"tv", L"\U0001F4FA"}, {"camera", L"\U0001F4F7"}, {"movie_camera", L"\U0001F3A5"}, {"headphones", L"\U0001F3A7"},
  {"microphone", L"\U0001F3A4"}, {"musical_note", L"\U0001F3B5"}, {"notes", L"\U0001F3B6"}, {"loud_sound", L"\U0001F50A"},
  {"mute", L"\U0001F507"}, {"bell", L"\U0001F514"}, {"lock", L"\U0001F512"}, {"key", L"\U0001F511"},
  {"hourglass", L"⌛"}, {"alarm_clock", L"⏰"}, {"calendar", L"\U0001F4C5"}, {"pushpin", L"\U0001F4CC"},
  {"link_symbol", L"\U0001F517"}, {"rocket", L"\U0001F680"}, {"airplane", L"✈️"}, {"race_car", L"\U0001F3CE️"},
  // food, animals, nature
  {"salt", L"\U0001F9C2"}, {"popcorn", L"\U0001F37F"}, {"pizza", L"\U0001F355"}, {"hamburger", L"\U0001F354"},
  {"fries", L"\U0001F35F"}, {"taco", L"\U0001F32E"}, {"cookie", L"\U0001F36A"}, {"cake", L"\U0001F370"},
  {"coffee", L"☕"}, {"beer", L"\U0001F37A"}, {"tropical_drink", L"\U0001F379"}, {"mushroom", L"\U0001F344"},
  {"fox_face", L"\U0001F98A"}, {"dog", L"\U0001F436"}, {"cat", L"\U0001F431"}, {"monkey_face", L"\U0001F435"},
  {"see_no_evil", L"\U0001F648"}, {"hear_no_evil", L"\U0001F649"}, {"speak_no_evil", L"\U0001F64A"}, {"frog", L"\U0001F438"},
  {"bird", L"\U0001F426"}, {"eagle", L"\U0001F985"}, {"penguin", L"\U0001F427"}, {"dragon", L"\U0001F409"},
  {"snake", L"\U0001F40D"}, {"turtle", L"\U0001F422"}, {"unicorn", L"\U0001F984"}, {"goat", L"\U0001F410"},
  {"sun", L"☀️"}, {"crescent_moon", L"\U0001F319"}, {"rainbow", L"\U0001F308"}, {"snowflake", L"❄️"},
  {"cloud", L"☁️"}, {"ocean", L"\U0001F30A"}, {"earth_americas", L"\U0001F30E"}, {"four_leaf_clover", L"\U0001F340"},
};
inline constexpr int kCount = (int)(sizeof kAll / sizeof kAll[0]);

// Discord's other names for the same emoji, so either spelling turns into it.
inline constexpr Entry kAliases[] = {
  {"+1", L"\U0001F44D"}, {"-1", L"\U0001F44E"}, {"thumbs_up", L"\U0001F44D"}, {"thumbs_down", L"\U0001F44E"},
  {"crossed_fingers", L"\U0001F91E"}, {"hand_with_index_and_middle_fingers_crossed", L"\U0001F91E"},
  {"waving_hand", L"\U0001F44B"}, {"raised_hand_with_fingers_splayed", L"\U0001F590️"}, {"hand_splayed", L"\U0001F590️"},
  {"rolling_on_the_floor_laughing", L"\U0001F923"}, {"lol", L"\U0001F602"}, {"lmao", L"\U0001F923"}, {"cry_laugh", L"\U0001F602"},
  {"smiley", L"\U0001F603"}, {"slightly_smiling_face", L"\U0001F642"}, {"slightly_frowning_face", L"\U0001F641"},
  {"red_heart", L"❤️"}, {"<3", L"❤️"}, {"hundred", L"\U0001F4AF"}, {"flame", L"\U0001F525"},
  {"skull_crossbones", L"☠️"}, {"folded_hands", L"\U0001F64F"}, {"clapping", L"\U0001F44F"}, {"gg", L"\U0001F91D"},
  {"thinking_face", L"\U0001F914"}, {"face_palm", L"\U0001F926"}, {"person_facepalming", L"\U0001F926"},
  {"person_shrugging", L"\U0001F937"}, {"cool", L"\U0001F60E"}, {"party", L"\U0001F973"}, {"hugging", L"\U0001F917"},
  {"hug", L"\U0001F917"}, {"poo", L"\U0001F4A9"}, {"poop_emoji", L"\U0001F4A9"}, {"ok", L"\U0001F44C"},
  {"peace", L"✌️"}, {"victory", L"✌️"}, {"rock_on", L"\U0001F918"}, {"horns", L"\U0001F918"},
  {"strong", L"\U0001F4AA"}, {"flex", L"\U0001F4AA"}, {"check", L"✅"}, {"heavy_check_mark", L"✔️"},
};

// The game's fighter codes (chat_wire.h, ":fox:", ":link:" and the rest) stay fighter icons, never emoji.
inline constexpr const char* kFighterCodes[] = {"falcon", "dk", "fox", "gnw", "kirby", "bowser", "link", "luigi", "mario", "marth",
  "mewtwo", "ness", "peach", "pikachu", "ics", "puff", "samus", "yoshi", "zelda", "sheik", "falco", "ylink", "doc", "roy", "pichu",
  "ganon", "walter", "bailey"};

// The emoji for a name (no colons), or nullptr.
inline const wchar_t* by_name(const char* name, size_t n) {
  for (const char* f : kFighterCodes) if (std::strlen(f) == n && std::strncmp(f, name, n) == 0) return nullptr;
  for (const auto& e : kAll) if (std::strlen(e.name) == n && std::strncmp(e.name, name, n) == 0) return e.glyph;
  for (const auto& e : kAliases) if (std::strlen(e.name) == n && std::strncmp(e.name, name, n) == 0) return e.glyph;
  return nullptr;
}

// Every ":name:" in a message that names an emoji above becomes that emoji; anything else (":fox:", the game's fighter
// codes, ":walter:", times like 10:30:00) is kept as typed.
inline std::wstring with_codes(const std::wstring& s) {
  std::wstring out;
  out.reserve(s.size());
  size_t i = 0;
  while (i < s.size()) {
    if (s[i] == L':') {
      const size_t end = s.find(L':', i + 1);
      if (end != std::wstring::npos && end - i - 1 >= 1 && end - i - 1 <= 48) {
        std::string name;
        bool plain = true;
        for (size_t k = i + 1; k < end; ++k) {
          const wchar_t c = s[k];
          if (c > 127 || c == L' ') { plain = false; break; }
          name += (char)std::tolower((unsigned char)c);
        }
        if (plain) if (const wchar_t* g = by_name(name.c_str(), name.size())) { out += g; i = end + 1; continue; }
      }
    }
    out += s[i++];
  }
  return out;
}

}  // namespace launcher::emoji
