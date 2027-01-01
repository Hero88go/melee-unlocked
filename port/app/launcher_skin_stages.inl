// The Stages page (owner 12-22): people's custom stages to look at, rate, download and play, and your own to upload.
// Its data is launcher_stages.cpp; this draws it and hands it the clicks.
// SPDX-License-Identifier: GPL-2.0-or-later
namespace stages = launcher::stages;
enum StageButton { SB_BACK, SB_PLAY, SB_UNINSTALL, SB_REPORT, SB_TAKE_DOWN, SB_UPLOAD, SB_UP_CANCEL, SB_UP_GO, SB_RETRY, SB_GET, SB_CONNECT, SB_APPROVE };
constexpr UINT_PTR kStageSearchTimer = 0x47D;
double g_st_scroll = 0, g_st_scroll_max = 0; RECT g_st_area{};
std::vector<std::string> g_st_ids;          // this paint's cards: a click opens the stage it was drawn for
bool g_st_asked = false;                    // the first visit loads the list
int g_st_sure = -1;                         // Report or Delete pressed once: the next press does it
bool g_st_up_open = false; int g_st_up_pick = -1, g_st_up_skip = 0; std::vector<stages::Local> g_st_mine; RECT g_st_up_area{};

struct StagePic { std::unique_ptr<Gdiplus::Bitmap> image; ULONGLONG used = 0; };
// A stage's picture, cut to the box (16:9) and kept at the size it is drawn. False: nothing to draw yet.
bool stage_picture(HDC dc, const std::string& key, const std::string& jpeg, double x, double y, double w, double h, double r) {
  static std::map<std::string, StagePic> kept;
  const double k = dpi() / 96.0; const int pw = std::max(1, X(w)), ph = std::max(1, X(h));
  auto& pic = kept[key + "|" + std::to_string(pw)]; pic.used = GetTickCount64();
  if (!pic.image && !jpeg.empty()) {
    if (IStream* s = SHCreateMemStream((const BYTE*)jpeg.data(), (UINT)jpeg.size())) {
      Gdiplus::Bitmap whole(s);
      if (whole.GetLastStatus() == Gdiplus::Ok && whole.GetWidth() > 0 && whole.GetWidth() <= 4096 && whole.GetHeight() > 0 && whole.GetHeight() <= 4096) {
        auto cut = std::make_unique<Gdiplus::Bitmap>(pw, ph, PixelFormat32bppPARGB);
        Gdiplus::Graphics g(cut.get()); g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        const float iw = (float)whole.GetWidth(), ih = (float)whole.GetHeight(), f = std::max(pw / iw, ph / ih), dw = iw * f, dh = ih * f;
        g.DrawImage(&whole, (pw - dw) / 2, (ph - dh) / 2, dw, dh); pic.image = std::move(cut);
      }
      s->Release();
    }
  }
  const bool have = pic.image != nullptr;
  if (have) {
    Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    Gdiplus::GraphicsPath path; round_path(path, X(x), X(y), pw, ph, r * k);
    Gdiplus::TextureBrush brush(pic.image.get()); brush.TranslateTransform((float)X(x), (float)X(y)); g.FillPath(&brush, &path);
  }
  while (kept.size() > 160) { auto old = kept.begin(); for (auto it = kept.begin(); it != kept.end(); ++it) if (it->second.used < old->second.used) old = it; kept.erase(old); }
  return have;
}
void stage_picture_of(HDC dc, const stages::Card& c, double x, double y, double w, double h, double r) {
  if (c.pic && stage_picture(dc, c.id, stages::picture(c.id), x, y, w, h, r)) return;
  fill_box(dc, x, y, w, h, r, P.page); icon(dc, I_BUILD, x + w / 2 - 17, y + h / 2 - 17, 34, P.line_strong);
}
void star(HDC dc, double x, double y, double px, COLORREF c) {
  const double k = dpi() / 96.0; Gdiplus::PointF p[10];
  for (int i = 0; i < 10; ++i) { const double a = -1.5707963 + i * 0.62831853, rr = (i & 1 ? 0.21 : 0.5) * px; p[i] = {(float)((x + px / 2 + rr * cos(a)) * k), (float)((y + px / 2 + rr * sin(a)) * k)}; }
  Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias); Gdiplus::SolidBrush b(gc(c)); g.FillPolygon(&b, p, 10);
}
void stars(HDC dc, double x, double y, double px, double value) { for (int i = 0; i < 5; ++i) star(dc, x + i * (px + 3), y, px, value >= i + 0.5 ? kTier[2] : P.line_strong); }
std::wstring one_digit(double v) { wchar_t b[16]; swprintf_s(b, L"%.1f", v); return b; }
std::wstring grouped(int n) { std::wstring s = std::to_wstring(n); for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, L","); return s; }
std::wstring edit_text(HWND e) { if (!e) return {}; std::wstring t(GetWindowTextLengthW(e) + 1, L'\0'); t.resize(GetWindowTextW(e, t.data(), (int)t.size())); return t; }
// Several lines of plain text in a box, cut with dots when it is too long.
void paragraph(HDC dc, const std::wstring& s0, RECT r, HFONT f, COLORREF c, UINT align = DT_LEFT) {
  const std::wstring s = L10(s0); HGDIOBJ o = SelectObject(dc, f); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, c);
  DrawTextW(dc, s.c_str(), -1, &r, align | DT_TOP | DT_WORDBREAK | DT_NOPREFIX | DT_END_ELLIPSIS | DT_EDITCONTROL); SelectObject(dc, o);
}
void stages_hide_edits() { for (HWND e : {g_st_search, g_st_name, g_st_about}) if (e && IsWindowVisible(e)) ShowWindow(e, SW_HIDE); }
int g_st_tab = 0;
void stages_load() { stages::show((stages::Tab)g_st_tab, edit_text(g_st_search)); g_st_scroll = 0; }
void stages_open_page() { g_page = 2; if (!g_st_asked) { g_st_asked = true; stages_load(); } }

// A card is as wide as its column: the columns share the page's whole width, the picture keeps its 16:9.
constexpr double kStageCard = 232, kStageGap = 12;
double stage_picture_h(double cw) { return (cw - 12) * 124 / 220; }
double stage_card_h(double cw) { return stage_picture_h(cw) + 126; }
void stage_card(HDC dc, const stages::Card& s, int i, double cx, double cy, double cw) {
  const double ph = stage_picture_h(cw), ch = stage_card_h(cw), below = cy + ph - 124;   // what is under the picture moves with it
  const RECT whole = R(cx, cy, cw, ch); RECT seen{};
  if (!IntersectRect(&seen, &whole, &g_st_area)) return;
  auto place = [&](RECT r, int act) { RECT v{}; if (IntersectRect(&v, &r, &g_st_area)) hit(v, act, i); };   // never under the tabs
  fill_box(dc, cx, cy, cw, ch, 10, P.raised); if (is_hot(A_ST_CARD, i)) line_box(dc, cx, cy, cw, ch, 10, P.accent);
  place(whole, A_ST_CARD);
  stage_picture_of(dc, s, cx + 6, cy + 6, cw - 12, ph, 7);
  const std::wstring tag = stages::host_name(s.host);
  const double tw = text_w(dc, g_f12, tag) * 96.0 / dpi() + 14; fill_box(dc, cx + 12, below + 106, tw, 18, 9, P.shell); tx(dc, tag, cx + 12, below + 107.5, g_f12, P.text2, tw, DT_CENTER);
  mt(dc, s.name, cx + 12, below + 139, 21, RGB(255, 255, 255), cw - 24); tx(dc, fill(L"by {}", s.by), cx + 12, below + 158, g_f12, P.dim, cw - 24);
  stars(dc, cx + 12, below + 180, 14, s.stars); if (s.votes) tx(dc, one_digit(s.stars) + L" (" + grouped(s.votes) + L")", cx + 102, below + 179.5, g_f12, P.text2);
  tx(dc, s.reports ? fill(L"{} reports", grouped(s.reports)) : L"\u2193 " + grouped(s.gets), cx + 12, below + 179.5, g_f12, s.reports ? kLiveRed : P.dim, cw - 24, DT_RIGHT);
  const int moving = stages::progress(s.id); const bool have = stages::installed(s.id);
  const RECT b = R(cx + 12, below + 207, cw - 24, 32);
  if (moving >= 0) { fill_box(dc, cx + 12, below + 207, cw - 24, 32, 6, P.page); if (moving) fill_box(dc, cx + 12, below + 207, std::max(8.0, (cw - 24) * moving / 100.0), 32, 6, P.accent2); tx(dc, L"Getting it...", cx + 12, below + 215, g_f13b, P.text, cw - 24, DT_CENTER); }
  else if (have) { outline_button(dc, cx + 12, below + 207, cw - 24, 32, L"\u2713 Installed, play it", true, false, -1, i); g_hits.pop_back(); place(b, A_ST_GET); if (is_hot(A_ST_GET, i)) line_box(dc, cx + 12, below + 207, cw - 24, 32, 6, P.accent_hi); }
  else { frame_button(dc, cx + 12, below + 207, cw - 24, 32, L"Get", 20, A_ST_GET, i); g_hits.pop_back(); place(b, A_ST_GET); }
}
void stage_detail(HDC dc, const stages::View& v, double bottom) {
  const auto& d = v.detail; const auto& s = d.card;
  // A bigger window shows a bigger picture, as long as the two boxes under it still fit: 470 x 264 in the smallest.
  const double pw = std::max(470.0, std::min({page_right() - 244 - 250, (bottom - 350) * 470 / 264, 960.0})), ph = pw * 264 / 470, tw = pw + 250;
  const double ix = 244 + pw + 14, ry = 80 + ph + 14, ay = ry + 110;   // the card beside the picture, Rate it, About
  outline_button(dc, 244, 28, 74, 32, L"\u2190 Back", false, false, A_ST_BUTTON, SB_BACK);
  mt(dc, s.name, 334, 30, 36, RGB(255, 255, 255), tw - 90, 12);
  if (!v.open_problem.empty()) { tx(dc, v.open_problem, 244, 100, g_f15, P.text2, tw); return; }
  stage_picture_of(dc, s, 244, 80, pw, ph, 10);
  fill_box(dc, ix, 80, 236, ph, 10, P.raised);
  tx(dc, L"By", ix + 18, 94, g_f12, P.dim); mt(dc, s.by, ix + 18, 111, 22, RGB(255, 255, 255), 200);
  stars(dc, ix + 18, 142, 18, s.stars); tx(dc, s.votes ? one_digit(s.stars) + L"  (" + grouped(s.votes) + L")" : L"No ratings yet", ix + 130, 143, g_f13, P.text2, 100);
  tx(dc, s.gets == 1 ? std::wstring(L"1 download") : fill(L"{} downloads", grouped(s.gets)), ix + 18, 170, g_f13, P.text2);
  tx(dc, fill(L"Base: {}", L10(stages::host_name(s.host))), ix + 18, 189, g_f12, P.dim, 210);
  const bool have = stages::installed(s.id); const int moving = stages::progress(s.id);
  if (moving >= 0) { fill_box(dc, ix + 16, 218, 204, 40, 6, P.page); if (moving) fill_box(dc, ix + 16, 218, std::max(8.0, 204 * moving / 100.0), 40, 6, P.accent2); tx(dc, L"Getting it...", ix + 16, 230, g_f13b, P.text, 204, DT_CENTER); }
  else frame_button(dc, ix + 16, 218, 204, 40, have ? L"Play it" : L"Get", 24, A_ST_BUTTON, have ? SB_PLAY : SB_GET);
  double bx = ix + 16; const double bw = have ? 98 : 204;
  if (have) { outline_button(dc, bx, 266, bw, 30, L"Remove", false, false, A_ST_BUTTON, SB_UNINSTALL); bx += 106; }
  if (d.can_remove) outline_button(dc, bx, 266, bw, 30, g_st_sure == SB_TAKE_DOWN ? L"Sure?" : L"Delete", g_st_sure == SB_TAKE_DOWN, false, A_ST_BUTTON, SB_TAKE_DOWN);
  else if (!v.open_loading) outline_button(dc, bx, 266, bw, 30, g_st_sure == SB_REPORT ? L"Sure?" : L"Report", g_st_sure == SB_REPORT, false, A_ST_BUTTON, SB_REPORT);
  if (g_st_sure == SB_TAKE_DOWN && d.can_remove) tx(dc, L"This deletes it for everyone.", ix + 18, 311, g_f12, kAmber, 210);
  else if (have) tx(dc, L"\u2713 Installed. In the game: Custom stage.", ix + 18, 311, g_f12, kOk, 210);
  line_box(dc, 244, ry, tw, 96, 10, P.line_strong);
  mt(dc, L"Rate it", 262, ry + 16, 22, RGB(255, 255, 255));
  const bool named = v.signed_in && !v.needs_approval, may = v.signed_in && have && !d.mine && !v.open_loading;   // a star asks for the approval by itself
  int shown = d.my_rating; for (int i = 1; i <= 5; ++i) if (may && is_hot(A_ST_STAR, i)) shown = i;
  stars(dc, 262, ry + 46, 30, shown);
  if (may) for (int i = 0; i < 5; ++i) hit(R(262 + i * 33.0, ry + 44, 33, 34), A_ST_STAR, i + 1);
  tx(dc, d.my_rating ? fill(L"Your rating: {}", std::to_wstring(d.my_rating)) : may ? std::wstring(L"Click a star.") : std::wstring(), 440, ry + 53, g_f13, P.text2, 180);
  tx(dc, d.mine ? L"This is your stage." : !v.signed_in ? L"Connect YouGame to rate stages." : v.approving ? L"Press Approve in your browser." : !have ? L"Get it and play it, then rate it." : named ? L"You can change your rating any time." : L"YouGame asks you to approve Stages once.", 560, ry + 53, g_f12, P.dim, tw - 334, DT_RIGHT);
  const double h = std::clamp(bottom - 50 - ay, 96.0, 190.0);
  line_box(dc, 244, ay, tw, h, 10, P.line_strong);
  mt(dc, L"About", 262, ay + 16, 22, RGB(255, 255, 255));
  const bool said = !d.about.empty();
  paragraph(dc, said ? d.about : v.open_loading ? L"" : L"Its maker wrote nothing about it.", R(262, ay + 42, tw - 36, 36), g_f13, said ? P.text2 : P.dim);
  if (h >= 104) paragraph(dc, L"Online: if your opponent doesn't have this stage, their game gets it by itself before the match.", R(262, ay + 82, tw - 36, h - 90), g_f13, P.dim);
}
void stage_upload(HDC dc, const stages::View& v, double bottom) {
  const RECT all = RECT{X(216), 0, X(page_right() + 28), X(bottom)}; { Gdiplus::Graphics g(dc); Gdiplus::SolidBrush veil(Gdiplus::Color(170, 10, 6, 14)); g.FillRectangle(&veil, Gdiplus::Rect(all.left, all.top, all.right - all.left, all.bottom - all.top)); }
  hit(all, A_ST_KEEP);
  const double x = 216 + (page_right() + 28 - 216 - 560) / 2, y = std::max(8.0, (bottom - 494) / 2 - 10), ix = x + 24;
  box(dc, x, y, 560, 494, 12, &P.page, &P.line_strong);
  mt(dc, L"Upload a stage", ix, y + 18, 30, RGB(255, 255, 255));
  const auto& up = v.upload; using Step = stages::Upload::Step;
  const bool sending = up.step == Step::Sending;
  if (g_st_mine.empty()) {
    paragraph(dc, L"You haven't built a stage yet. In the game, open the Stage Builder and build one. It shows up here by itself.", R(ix, y + 60, 512, 90), g_f13, P.text2);
    for (HWND e : {g_st_name, g_st_about}) if (e && IsWindowVisible(e)) ShowWindow(e, SW_HIDE);
  } else {
    tx(dc, L"Pick one of your stages:", ix, y + 56, g_f13, P.text2);
    g_st_up_area = R(ix, y + 80, 236, 110); g_st_up_skip = std::clamp(g_st_up_skip, 0, std::max(0, (int)g_st_mine.size() - 3));
    for (int i = 0; i < 3 && i + g_st_up_skip < (int)g_st_mine.size(); ++i) {
      const int n = i + g_st_up_skip; const bool on = n == g_st_up_pick; const double ry = y + 80 + i * 36;
      box(dc, ix, ry, 236, 31, 7, on ? &P.accent2 : is_hot(A_ST_PICK, n) ? &P.raised : &P.shell, &P.line_strong); tx(dc, g_st_mine[n].name, ix + 12, ry + 7, g_f13, on ? RGB(255, 255, 255) : P.text2, 212);
      if (!sending) hit(R(ix, ry, 236, 31), A_ST_PICK, n);
    }
    Scroll bar; bar.total = (int)g_st_mine.size(); bar.fit = 3; bar.skip = g_st_up_skip; scrollbar(dc, bar, ix + 240, y + 80, 103);
    const double px = x + 276;
    if (!(!up.jpeg.empty() && g_st_up_pick >= 0 && stage_picture(dc, "up" + std::to_string(g_st_up_pick) + "." + std::to_string(up.jpeg.size()), up.jpeg, px, y + 80, 260, 146, 8))) {
      fill_box(dc, px, y + 80, 260, 146, 8, P.shell);
      tx(dc, up.step == Step::Picture ? L"Taking its picture..." : g_st_up_pick < 0 ? L"" : L"No picture", px, y + 145, g_f13, P.dim, 260, DT_CENTER);
    }
    tx(dc, L"The picture is taken in the game by itself.", px, y + 232, g_f12, P.dim, 262);
    tx(dc, L"Name", ix, y + 204, g_f12, P.dim); box(dc, ix, y + 222, 236, 32, 7, &P.page, &P.line_strong);
    tx(dc, L"About it (optional)", ix, y + 268, g_f12, P.dim); box(dc, ix, y + 286, 512, 64, 7, &P.page, &P.line_strong);
    place_edit(g_st_name, R(ix + 11, y + 230, 214, 18)); place_edit(g_st_about, R(ix + 11, y + 294, 490, 50));
    std::wstring line; COLORREF c = P.text2;
    if (g_st_up_pick >= 0 && g_st_up_pick < (int)g_st_mine.size() && !g_st_mine[g_st_up_pick].problem.empty()) line = g_st_mine[g_st_up_pick].problem, c = kAmber;
    else if (up.step == Step::Picture) line = L"The game is trying your stage out. This can take half a minute.";
    else if (sending) line = fill(L"Uploading... {}%", std::to_wstring(up.percent));
    else if (!up.note.empty()) line = up.note, c = kAmber;
    else if (up.checked) line = L"\u2713 Checked: the game loads it.", c = kOk;
    tx(dc, line, ix, y + 366, g_f13, c, 512);
    tx(dc, L"Everyone will see it under your YouGame name. You can delete it any time.", ix, y + 388, g_f12, P.dim, 512);
  }
  const bool ready = g_st_up_pick >= 0 && !up.blocked && (up.step == Step::Ready || up.step == Step::Failed);
  outline_button(dc, x + 280, y + 436, 110, 38, g_st_mine.empty() ? L"Close" : L"Cancel", false, false, A_ST_BUTTON, SB_UP_CANCEL);
  if (!g_st_mine.empty()) frame_button(dc, x + 400, y + 436, 136, 38, L"Upload", 23, A_ST_BUTTON, SB_UP_GO, !ready);
}
void stages_page(HDC dc, double bottom) {
  const auto v = stages::view(); const double right = page_right();
  static int named = -1;   // signed in or out while the page is open: what is mine, and what I may do, is asked again
  if (named != (int)v.signed_in) { if (named >= 0 && !g_st_up_open) { stages_load(); if (v.open) stages::open(v.detail.card.id); } named = v.signed_in; }
  if (g_st_up_open && v.upload.step == stages::Upload::Step::Done) { g_st_up_open = false; g_st_tab = (int)stages::Tab::Mine; stages::upload_close(); stages_hide_edits(); InvalidateRect(g_window, nullptr, FALSE); }
  g_st_ids.clear(); for (const auto& c : v.cards) g_st_ids.push_back(c.id);
  if (v.open && !g_st_up_open) { stages_hide_edits(); g_st_area = RECT{}; stage_detail(dc, v, bottom); return; }
  mt(dc, L"Stages", 244, 24.1, 46, RGB(255, 255, 255), 0, 12);
  frame_button(dc, right - 190, 21, 190, 44, L"Upload a stage", 24, A_ST_BUTTON, SB_UPLOAD);
  if (g_custom_stages_pick) {   // whether the game loads the custom stage an opponent picks: said and changed here, where stages are
    const std::wstring words = L10(L"Opponents' stages"); const bool on = g_custom_stages != launcher::custom_stages::kOff, hot = is_hot(A_SB_DOWNLOADS, 0);
    const double sx = right - 202 - 34, x = sx - 8 - text_w(dc, g_f13, words) * 96.0 / dpi();   // the lobby Beta's switch
    tx(dc, words, x, 34, g_f13, hot ? P.text : P.text2);
    fill_box(dc, sx, 35, 28, 16, 8, on ? P.accent : P.line_strong); dot(dc, sx + (on ? 20 : 8), 43, 12, RGB(255, 255, 255));
    hit(R(x - 6, 28, sx + 34 - x, 30), A_SB_DOWNLOADS);
  }
  const wchar_t* tabs[] = {L"Popular", L"New", L"Top rated", L"Mine", L"Reported"}; double x = 244;
  for (int i = 0; i < (v.moderator ? 5 : 4); ++i) {
    const double w = text_w(dc, g_f13b, tabs[i]) * 96.0 / dpi() + 26; const bool on = i == g_st_tab;
    if (on) fill_box(dc, x, 82, w, 30, 15, P.accent2); else { if (is_hot(A_ST_TAB, i)) fill_box(dc, x, 82, w, 30, 15, P.raised); line_box(dc, x, 82, w, 30, 15, P.line_strong); }
    tx(dc, tabs[i], x, 88.5, g_f13b, on ? RGB(255, 255, 255) : P.text2, w, DT_CENTER); hit(R(x, 82, w, 30), A_ST_TAB, i); x += w + 8;
  }
  box(dc, right - 220, 82, 220, 30, 7, &P.page, &P.line_strong); icon(dc, I_SEARCH, right - 211, 89, 16, P.dim);
  if (g_st_up_open) stages_hide_edits(); else { for (HWND e : {g_st_name, g_st_about}) if (e && IsWindowVisible(e)) ShowWindow(e, SW_HIDE); place_edit(g_st_search, R(right - 188, 89, 180, 18)); }
  const double top = 126, view_h = bottom - 44 - top; g_st_area = RECT{X(244) - 2, X(top), X(right) + 2, X(top + view_h)};
  const int cols = std::max(1, (int)((right - 244 + kStageGap) / (kStageCard + kStageGap))), rows = ((int)v.cards.size() + cols - 1) / cols;
  const double cw = (right - 244 - (cols - 1) * kStageGap) / cols, pitch = stage_card_h(cw) + kStageGap;
  g_st_scroll_max = std::max(0.0, rows * pitch - kStageGap - view_h); g_st_scroll = std::clamp(g_st_scroll, 0.0, g_st_scroll_max);
  const std::wstring middle = !v.problem.empty() ? v.problem : !v.cards.empty() ? L"" : v.loading ? L"Loading stages..." :
      g_st_tab == (int)stages::Tab::Mine ? (!v.signed_in ? L"Connect YouGame to see your stages." : v.approving ? L"Press Approve in your browser." : v.needs_approval ? L"YouGame asks you to approve Stages once." : L"You haven't uploaded a stage yet.") : !v.query.empty() ? L"No stage with that name or creator." : L"No stages here yet. Upload the first one.";
  if (!middle.empty()) {
    tx(dc, middle, 244, top + 90, g_f15, P.text2, right - 244, DT_CENTER);
    if (!v.problem.empty()) outline_button(dc, (244 + right) / 2 - 55, top + 122, 110, 32, L"Try again", false, false, A_ST_BUTTON, SB_RETRY);
    else if (g_st_tab == (int)stages::Tab::Mine && !v.signed_in) outline_button(dc, (244 + right) / 2 - 75, top + 122, 150, 32, L"Connect YouGame", true, false, A_ST_BUTTON, SB_CONNECT);
    else if (g_st_tab == (int)stages::Tab::Mine && v.needs_approval && !v.approving) outline_button(dc, (244 + right) / 2 - 75, top + 122, 150, 32, L"Approve", true, false, A_ST_BUTTON, SB_APPROVE);
  } else {
    const int saved = SaveDC(dc); IntersectClipRect(dc, g_st_area.left, g_st_area.top, g_st_area.right, g_st_area.bottom);
    for (int i = 0; i < (int)v.cards.size(); ++i) stage_card(dc, v.cards[i], i, 244 + (i % cols) * (cw + kStageGap), top + (i / cols) * pitch - g_st_scroll, cw);
    RestoreDC(dc, saved);
    if (g_st_scroll_max > 0) { const double th = std::max(24.0, view_h * view_h / (g_st_scroll_max + view_h)); fill_box(dc, right + 8, top, 4, view_h, 2, P.soft_shell); fill_box(dc, right + 8, top + (view_h - th) * g_st_scroll / g_st_scroll_max, 4, th, 2, P.dim); }
    if (!v.loading && (int)v.cards.size() < v.total && g_st_scroll > g_st_scroll_max - 300) stages::more();
  }
  if (g_st_up_open) stage_upload(dc, v, bottom);
}
bool stages_wheel(POINT p, int delta) {
  if (g_page != 2) return false;
  if (g_st_up_open) { const int before = g_st_up_skip; if (PtInRect(&g_st_up_area, p)) g_st_up_skip = std::clamp(g_st_up_skip - (delta > 0 ? 1 : -1), 0, std::max(0, (int)g_st_mine.size() - 3)); return g_st_up_skip != before; }
  if (!PtInRect(&g_st_area, p)) return false;
  const double before = g_st_scroll; g_st_scroll = std::clamp(g_st_scroll - delta * 90.0 / WHEEL_DELTA, 0.0, g_st_scroll_max); return g_st_scroll != before;
}
void stages_pick(int n) {
  if (n < 0 || n >= (int)g_st_mine.size()) return;
  g_st_up_pick = n; stages::upload_close();
  std::wstring name = g_st_mine[n].unnamed ? L"" : g_st_mine[n].name; if (name.size() > 32) name.resize(32); SetWindowTextW(g_st_name, name.c_str());
  if (g_st_mine[n].problem.empty()) stages::prepare(g_st_mine[n]);
}
void stages_play() { toast(L"In the game: VS Mode, then Custom stage on the stage select."); if (g_cb.play_offline) g_cb.play_offline(); }
void stages_act(int a, int arg) {
  const auto v = stages::view(); const std::string id = v.detail.card.id;
  const int sure = std::exchange(g_st_sure, -1);
  if (a == A_ST_TAB) { g_st_tab = arg; stages_load(); }
  else if (a == A_ST_CARD) { if (arg >= 0 && arg < (int)g_st_ids.size()) stages::open(g_st_ids[arg]); }
  else if (a == A_ST_GET) { if (arg >= 0 && arg < (int)g_st_ids.size()) { if (stages::installed(g_st_ids[arg])) { if (!launcher::yglobby::repeat_press()) stages_play(); } else stages::get(g_st_ids[arg]); } }
  else if (a == A_ST_STAR) stages::rate(id, arg);
  else if (a == A_ST_PICK) stages_pick(arg);
  else if (a == A_ST_BUTTON) switch (arg) {
    case SB_BACK: stages::close(); break;
    case SB_PLAY: if (!launcher::yglobby::repeat_press()) stages_play(); break;
    case SB_GET: stages::get(id); break;
    case SB_UNINSTALL: stages::uninstall(id); break;
    case SB_REPORT: if (!v.signed_in) toast(L"Connect YouGame to report a stage."); else if (sure == SB_REPORT) stages::report(id); else g_st_sure = SB_REPORT; break;
    case SB_TAKE_DOWN: if (sure == SB_TAKE_DOWN) stages::take_down(id); else g_st_sure = SB_TAKE_DOWN; break;
    case SB_RETRY: stages_load(); break;
    case SB_APPROVE: stages::approve(); break;
    case SB_CONNECT: if (g_cb.status_click) g_cb.status_click(1); break;
    case SB_UPLOAD:
      if (!v.signed_in) { toast(L"Connect YouGame to upload a stage."); if (g_cb.status_click) g_cb.status_click(1); break; }
      if (v.needs_approval) { stages::approve(); break; }
      g_st_mine = stages::exported(); g_st_up_open = true; g_st_up_pick = -1; g_st_up_skip = 0; stages::upload_close();
      SetWindowTextW(g_st_name, L""); SetWindowTextW(g_st_about, L""); if (!g_st_mine.empty()) stages_pick(0); break;
    case SB_UP_CANCEL: g_st_up_open = false; stages::upload_close(); stages_hide_edits(); break;
    case SB_UP_GO: if (g_st_up_pick >= 0 && g_st_up_pick < (int)g_st_mine.size()) stages::send(g_st_mine[g_st_up_pick], edit_text(g_st_name), edit_text(g_st_about)); break;
  }
}
void stages_edits() {   // with the window's other boxes
  auto make = [](DWORD style, int limit) { HWND e = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | style, 0, 0, 10, 10, g_window, nullptr, GetModuleHandleW(nullptr), nullptr); SendMessageW(e, WM_SETFONT, (WPARAM)g_f13, FALSE); SendMessageW(e, EM_LIMITTEXT, limit, 0); return e; };
  g_st_search = make(ES_AUTOHSCROLL, 40); SendMessageW(g_st_search, EM_SETCUEBANNER, TRUE, (LPARAM)L10(L"Name or creator").c_str());
  g_st_name = make(ES_AUTOHSCROLL, 32); g_st_about = make(ES_MULTILINE | ES_AUTOVSCROLL, 200);
}
