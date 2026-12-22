// SPDX-License-Identifier: GPL-2.0-or-later
#include "signin_overlay.h"
#include "host_skin.h"
#include "pc_settings_lang.h"

#include "qr_code.h"
#include "yougame_link.h"
#include "yougame_signin.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>

namespace signin_overlay {
namespace {

using yougame::signin::Button;
using yougame::signin::Screen;
namespace words = yougame::signin;

ImVec4 kText(1.0f, 0.97f, 0.99f, 1.0f);   // UI thread; the Redesigned UI's paper and mist while it is on
ImVec4 kSoft(0.78f, 0.76f, 0.84f, 1.0f);
const ImU32 kPink = IM_COL32(245, 40, 140, 255);

// The box's words in the player's language (lang/pc-settings). The sign-in model writes some lines from parts
// ("Signed in as Ada.", "Updating... 42%"), so a line with no translation of its own is translated a sentence at a time,
// and a sentence that holds a name or a number is matched against these patterns.
std::string shown(const std::string& english) {
  if (english.empty()) return english;
  const char* whole = settings_lang::text(english.c_str());
  if (whole != english.c_str()) return whole;
  static const char* const kPatterns[] = {"Signed in as %s.", "Signed in as %s", "Version %s is ready.",
                                          "This copy of Melee is out of date (the latest is %s)."};
  const auto sentence = [](const std::string& part) -> std::string {
    const char* direct = settings_lang::text(part.c_str());
    if (direct != part.c_str()) return direct;
    for (const char* pattern : kPatterns) {
      const std::string p = pattern;
      const size_t hole = p.find("%s");
      const std::string pre = p.substr(0, hole), post = p.substr(hole + 2);
      if (part.size() <= pre.size() + post.size() || part.compare(0, pre.size(), pre) != 0 ||
          part.compare(part.size() - post.size(), post.size(), post) != 0)
        continue;
      std::string out = settings_lang::text(pattern);
      if (out == p) return part;
      const size_t at = out.find("%s");
      if (at != std::string::npos) out.replace(at, 2, part.substr(pre.size(), part.size() - pre.size() - post.size()));
      return out;
    }
    return part;
  };
  std::string out;
  size_t line_start = 0;
  while (line_start <= english.size()) {
    size_t line_end = english.find('\n', line_start);
    if (line_end == std::string::npos) line_end = english.size();
    const std::string line = english.substr(line_start, line_end - line_start);
    const char* line_shown = settings_lang::text(line.c_str());
    if (line_shown != line.c_str()) out += line_shown;
    else {
      // Sentences end at . ? or ! followed by a space.
      size_t from = 0;
      for (size_t i = 0; i < line.size(); ++i) {
        if ((line[i] == '.' || line[i] == '?' || line[i] == '!') && i + 1 < line.size() && line[i + 1] == ' ') {
          out += sentence(line.substr(from, i + 1 - from)) + " ";
          from = i + 2;
        }
      }
      out += sentence(line.substr(from));
    }
    if (line_end == english.size()) break;
    out += '\n';
    line_start = line_end + 1;
  }
  return out;
}

// `pattern` with each %s replaced by the next value, in order (a translation keeps the English's order of values).
std::string fill(std::string pattern, std::initializer_list<std::string> values) {
  size_t from = 0;
  for (const std::string& value : values) {
    const size_t at = pattern.find("%s", from);
    if (at == std::string::npos) break;
    pattern.replace(at, 2, value);
    from = at + value.size();
  }
  return pattern;
}

const char* label(Button b) {
  switch (b) {
    case Button::NewCode: return words::kNewCode;
    case Button::TryAgain: return words::kTryAgain;
    case Button::Browser: return words::kBrowserButton;
    case Button::Back: return words::kBack;
    case Button::OpenApp: return words::kOpenApp;
    case Button::GetApp: return words::kGetApp;
    case Button::Offline: return words::kPlayOffline;
    case Button::Update: return words::kUpdate;
    case Button::Cancel: return words::kCancel;
    case Button::Restart: return words::kRestartNow;
    case Button::Feedback: return words::kFeedback;
    case Button::OpenOnYouGame: return words::kOpenOnYouGame;
    case Button::None: break;
  }
  return "";
}

// ImGui sizes fonts by its base size times the style's scales: undo those so `px` is window pixels.
float font_size(float px) {
  const ImGuiStyle& s = ImGui::GetStyle();
  const float scale = std::max(0.01f, s.FontScaleMain * s.FontScaleDpi);
  return std::max(8.0f, px / scale);
}

void centred_text(const std::string& english, float px, const ImVec4& colour) {
  const std::string text = shown(english);
  ImGui::PushFont(nullptr, font_size(px));
  const float w = ImGui::CalcTextSize(text.c_str()).x, avail = ImGui::GetContentRegionAvail().x;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail - w) * 0.5f));
  ImGui::TextColored(colour, "%s", text.c_str());
  ImGui::PopFont();
}

void wrapped_text(const std::string& english, float px, const ImVec4& colour) {
  const std::string text = shown(english);
  ImGui::PushFont(nullptr, font_size(px));
  ImGui::PushStyleColor(ImGuiCol_Text, colour);
  ImGui::TextWrapped("%s", text.c_str());
  ImGui::PopStyleColor();
  ImGui::PopFont();
}

// The QR, black on white with a quiet zone of four modules, whole pixels per module so a camera reads
// clean edges. `side` is the most room it may take.
void draw_qr(const qr_code::Matrix& m, float side) {
  if (m.size <= 0) return;
  const int quiet = 4, total = m.size + quiet * 2;
  const float module = std::max(2.0f, std::floor(side / (float)total));
  const float full = module * (float)total;
  const float avail = ImGui::GetContentRegionAvail().x;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail - full) * 0.5f));
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(at, ImVec2(at.x + full, at.y + full), IM_COL32(255, 255, 255, 255));
  for (int y = 0; y < m.size; ++y) {
    for (int x = 0; x < m.size;) {
      if (!m.at(x, y)) { ++x; continue; }
      int run = x;
      while (run < m.size && m.at(run, y)) ++run;   // one rectangle per run of dark modules
      const float x0 = at.x + (float)(x + quiet) * module, y0 = at.y + (float)(y + quiet) * module;
      dl->AddRectFilled(ImVec2(x0, y0), ImVec2(at.x + (float)(run + quiet) * module, y0 + module), IM_COL32(0, 0, 0, 255));
      x = run;
    }
  }
  ImGui::Dummy(ImVec2(full, full));
}

bool g_was_open = false;
Screen g_last_screen = Screen::Closed;
std::string g_qr_text;
qr_code::Matrix g_qr;

}  // namespace

bool open() { return yougame::sign_in_showing(); }

void back() { yougame::sign_in_press(Button::Back); }

void draw(float x0, float y0, float x1, float y1) {
  if (!yougame::sign_in_showing()) { g_was_open = false; g_last_screen = Screen::Closed; return; }
  yougame::signin::View v;
  yougame::sign_in_view(v);
  if (v.screen == Screen::Closed) { g_was_open = false; g_last_screen = Screen::Closed; return; }
  const bool appearing = !g_was_open;
  const bool new_screen = appearing || v.screen != g_last_screen;
  g_was_open = true;
  g_last_screen = v.screen;

  const float gw = std::max(1.0f, x1 - x0), gh = std::max(1.0f, y1 - y0), u = gh / 480.0f;
  ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(0, 0, 0, 165));

  const float card_w = std::min(gw * 0.86f, 360.0f * u);
  ImGui::SetNextWindowPos(ImVec2((x0 + x1) * 0.5f, (y0 + y1) * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(card_w, 0.0f), ImGuiCond_Always);
  // Focused every frame it shows, not only as it appears: the box owns the keyboard and the routed pad
  // while it is up, so A and Enter press its buttons even after another window took the focus.
  ImGui::SetNextWindowFocus();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f * u);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f * u, 14.0f * u));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f * u, 6.0f * u));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f * u);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f * u, 6.0f * u));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.075f, 0.065f, 0.115f, 0.97f));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.96f, 0.16f, 0.55f, 0.55f));
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.18f, 0.28f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.96f, 0.16f, 0.55f, 0.75f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.96f, 0.16f, 0.55f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
  // Redesigned UI (DIRECTION.md 6.13, 6.15): the Main Stage control set over the stock look (0 radius,
  // ink plate, signal focus and edge, Barlow), and a (10, 10) hard shadow. Same layout.
  const bool skin = gx::host_skin::active();
  const gx::host_skin::WindowStyle main_stage(skin);
  kText = skin ? ImGui::ColorConvertU32ToFloat4(gx::host_skin::col::paper()) : ImVec4(1.0f, 0.97f, 0.99f, 1.0f);
  kSoft = skin ? ImGui::ColorConvertU32ToFloat4(gx::host_skin::col::mist()) : ImVec4(0.78f, 0.76f, 0.84f, 1.0f);
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
  Button pressed = Button::None;
  if (ImGui::Begin("##yougame_sign_in", nullptr, flags)) {
    const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    if (skin) {
      ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(at.x + 10.0f * u, at.y + 10.0f * u),
                                                    ImVec2(at.x + size.x + 10.0f * u, at.y + size.y + 10.0f * u),
                                                    gx::host_skin::col::void_(0.55f));
      ImGui::GetWindowDrawList()->AddRectFilled(at, ImVec2(at.x + 6.0f * u, at.y + size.y), gx::host_skin::col::signal());
    } else {
      ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(at.x + 1.0f, at.y + 10.0f * u), ImVec2(at.x + 5.0f * u, at.y + size.y - 10.0f * u), kPink, 3.0f);
    }

    ImGui::PushFont(skin ? gx::host_skin::font(gx::host_skin::Face::Title) : nullptr, font_size((skin ? 24.0f : 19.0f) * u));
    ImGui::TextColored(kText, "%s", settings_lang::text(v.title.empty() ? words::kTitle : v.title.c_str()));
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, 2.0f * u));

    switch (v.screen) {
      case Screen::Asking: wrapped_text(words::kAsking, 13.0f * u, kSoft); break;
      case Screen::Code: {
        const std::string where = v.verify_display.empty() ? std::string("yougame.co/link") : v.verify_display;
        wrapped_text(fill(settings_lang::text("Go to %s and enter %s"), {where, v.user_code}), 13.0f * u, kText);
        ImGui::Dummy(ImVec2(0, 2.0f * u));
        centred_text(v.user_code, 40.0f * u, kText);
        if (v.qr_text != g_qr_text) { g_qr_text = v.qr_text; g_qr = qr_code::encode(g_qr_text); }
        if (g_qr.size > 0) {
          ImGui::Dummy(ImVec2(0, 2.0f * u));
          draw_qr(g_qr, std::min(card_w * 0.62f, 150.0f * u));
          centred_text(words::kScan, 11.0f * u, kSoft);
        }
        centred_text(fill(settings_lang::text("Code expires in %s"), {words::clock(v.seconds)}), 11.0f * u, kSoft);
        break;
      }
      case Screen::Busy:
        wrapped_text(fill(settings_lang::text("YouGame is busy. Trying again in %s s"), {std::to_string(v.seconds)}), 13.0f * u, kText);
        break;
      case Screen::Expired: wrapped_text(words::kExpired, 13.0f * u, kText); break;
      case Screen::Failed:
      case Screen::NotYet: wrapped_text(v.message.empty() ? std::string(words::kFailed) : v.message, 13.0f * u, kText); break;
      case Screen::Browser:
        wrapped_text(words::kBrowser, 13.0f * u, kText);
        if (!v.user_code.empty()) centred_text(v.user_code, 22.0f * u, kText);   // the /link page's code
        break;
      case Screen::Window: wrapped_text(v.message.empty() ? std::string(words::kWindow) : v.message, 13.0f * u, kText); break;
      case Screen::SignedIn: centred_text(v.message, 22.0f * u, kText); break;
      case Screen::Looking:
      case Screen::Opening: wrapped_text(v.message, 13.0f * u, kSoft); break;
      case Screen::AppClosed:
      case Screen::NoApp:
      case Screen::Admin: wrapped_text(v.message, 13.0f * u, kText); break;
      // Update to play online (yougame_signin.h Update): the model writes each line whole.
      case Screen::UpdateChecking:
      case Screen::UpdateDownloading:
      case Screen::UpdateRestarting: wrapped_text(v.message, 13.0f * u, kSoft); break;
      case Screen::UpdateOffered:
      case Screen::UpdateReady:
      case Screen::UpdateRestartFailed:
      case Screen::UpdateFailed:
      case Screen::UpdateNotAppCopy:
      case Screen::UpdateOldApp:
      case Screen::UpdateLatest:
      case Screen::UpdateNoCheck:
      case Screen::Home: wrapped_text(v.message, 13.0f * u, kText); break;
      case Screen::Closed: break;
    }

    // The buttons, one row, the first one focused whenever the screen changes (A presses it).
    ImGui::Dummy(ImVec2(0, 4.0f * u));
    ImGui::PushFont(nullptr, font_size(13.0f * u));
    bool first = true;
    // One row while they fit, the next button on a new line when it wouldn't (three on the YouGame box).
    const float row_x2 = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    for (Button b : v.buttons) {
      if (b == Button::None) continue;
      const char* caption = settings_lang::widget_label(label(b));
      const float w = ImGui::CalcTextSize(caption, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
      if (!first && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + w <= row_x2) ImGui::SameLine();
      if (first && new_screen) { ImGui::SetKeyboardFocusHere(); ImGui::SetNavCursorVisible(true); }
      if (ImGui::Button(caption)) pressed = b;
      first = false;
    }
    ImGui::PopFont();
    // B on the controller is Back (Esc is Back from the window procedure: yougame::sign_in_escape).
    if (pressed == Button::None && !appearing && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) pressed = Button::Back;
  }
  ImGui::End();
  ImGui::PopStyleColor(6);
  ImGui::PopStyleVar(6);
  if (pressed != Button::None) yougame::sign_in_press(pressed);
}

}  // namespace signin_overlay
