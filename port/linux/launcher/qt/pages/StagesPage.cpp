// SPDX-License-Identifier: GPL-2.0-or-later
#include "StagesPage.h"
#include "launcher_custom_stages.h"
#include "../MeleeText.h"
#include "../SkinPaint.h"
#include "../Theme.h"

#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace pages {
using namespace theme;
namespace stages = launcher::stages;

namespace {
enum Act { S_TAB, S_CARD, S_GET, S_BUTTON, S_STAR, S_PICK, S_KEEP };
enum Button { B_BACK, B_PLAY, B_UNINSTALL, B_REPORT, B_TAKE_DOWN, B_UPLOAD, B_UP_CANCEL, B_UP_GO, B_RETRY, B_GET, B_CONNECT, B_APPROVE, B_OPPONENTS };
QString q(const std::wstring& s) { return QString::fromStdWString(s); }
QString L(const char* english) { return L10(QString::fromUtf8(english)); }
QString fill(const char* english, const QString& a) { return L(english).replace(QStringLiteral("{}"), a); }
QString grouped(int n) { QString s = QString::number(n); for (int i = int(s.size()) - 3; i > 0; i -= 3) s.insert(i, QLatin1Char(',')); return s; }
const QColor kStar(0xF0, 0xC2, 0x4A);
void star(QPainter& p, double x, double y, double px, const QColor& c) {
  QPolygonF s;
  for (int i = 0; i < 10; ++i) { const double a = -1.5707963 + i * 0.62831853, r = (i & 1 ? 0.21 : 0.5) * px; s << QPointF(x + px / 2 + r * std::cos(a), y + px / 2 + r * std::sin(a)); }
  p.save(); p.setRenderHint(QPainter::Antialiasing); p.setPen(Qt::NoPen); p.setBrush(c); p.drawPolygon(s); p.restore();
}
void stars(QPainter& p, double x, double y, double px, double value) { for (int i = 0; i < 5; ++i) star(p, x + i * (px + 3), y, px, value >= i + 0.5 ? kStar : pal().line_strong); }
void paragraph(QPainter& p, const QString& s, const QRectF& r, const QColor& c) {
  p.setFont(theme::font(Face::F13)); p.setPen(c); p.drawText(r, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap | Qt::TextWrapAnywhere, s);
}
}  // namespace

StagesPage::StagesPage(QWidget* parent) : QWidget(parent) {
  setMouseTracking(true);
  setAccessibleName(L("Stages"));
  search_ = new QLineEdit(this); search_->setPlaceholderText(L("Name or creator")); search_->setAccessibleName(L("Name or creator")); search_->setMaxLength(40);
  name_ = new QLineEdit(this); name_->setAccessibleName(L("Name")); name_->setMaxLength(32); name_->hide();
  about_ = new QPlainTextEdit(this); about_->setAccessibleName(L("About it (optional)")); about_->hide();
  connect(about_, &QPlainTextEdit::textChanged, this, [this] { if (about_->toPlainText().size() > 200) { about_->setPlainText(about_->toPlainText().left(200)); about_->moveCursor(QTextCursor::End); } });
  for (QLineEdit* e : {search_, name_}) { e->setFrame(false); e->setFocusPolicy(Qt::ClickFocus); }
  about_->setFrameShape(QFrame::NoFrame); about_->setFocusPolicy(Qt::ClickFocus);
  wait_ = new QTimer(this); wait_->setSingleShot(true); wait_->setInterval(350);
  connect(wait_, &QTimer::timeout, this, [this] { load(); });
  connect(search_, &QLineEdit::textChanged, this, [this] { if (asked_) wait_->start(); });
}

double StagesPage::scale() const { return parentWidget() && parentWidget()->parentWidget() ? std::min({1.0, parentWidget()->parentWidget()->width() / 1264.0, parentWidget()->parentWidget()->height() / 560.0}) : 1.0; }
void StagesPage::load() { scroll_ = 0; stages::show(stages::Tab(tab_), search_->text().trimmed().toStdWString()); update(); }
void StagesPage::shown() { if (!asked_) { asked_ = true; load(); } }
void StagesPage::refresh() { if (isVisible()) update(); }
void StagesPage::resizeEvent(QResizeEvent*) { update(); }

void StagesPage::place(QWidget* w, const QRectF& r, bool on) {
  if (!on) { if (w->isVisible()) w->hide(); return; }
  const double f = scale(); const QRect at(int(r.x() * f), int(r.y() * f), int(r.width() * f), int(r.height() * f));
  const QString css = QStringLiteral("background: %1; color: %2; border: none;").arg(pal().page.name(), pal().text.name());
  if (w->geometry() != at) w->setGeometry(at);
  if (w->styleSheet() != css) w->setStyleSheet(css);
  if (const QFont font = font_px(13 * f, QFont::Normal); w->font() != font) w->setFont(font);
  if (!w->isVisible()) w->show();
}
void StagesPage::frame_button(QPainter& p, const QRectF& r, const QString& label, double n, int act, int arg, bool dark) {
  if (!dark) hit(r, act, arg);
  const auto& P = pal(); const bool on = !dark && hot(act, arg);
  melee_text::frame(p, r, dark ? darker(P.accent, 0.45) : on ? P.accent_hi : P.accent, dark ? darker(P.accent2, 0.45) : P.accent2, dark ? darker(P.rim, 0.6) : P.rim);
  melee_text::draw(p, label, r.x(), r.y() + (r.height() - n * 0.78) / 2, n, dark ? QColor(150, 150, 160) : QColor(Qt::white), r.width(), 0, Qt::AlignHCenter);
}
void StagesPage::outline_button(QPainter& p, const QRectF& r, const QString& label, bool accent, int act, int arg) {
  const auto& P = pal(); hit(r, act, arg);
  if (hot(act, arg)) fill_box(p, r.x(), r.y(), r.width(), r.height(), 6, P.raised);
  line_box(p, r.x(), r.y(), r.width(), r.height(), 6, accent ? P.accent : P.line_strong);
  tx(p, label, r.x(), r.y() + (r.height() - 17) / 2, theme::font(Face::F13), accent ? P.accent : P.text, r.width(), Qt::AlignHCenter);
}
bool StagesPage::picture(QPainter& p, const QString& key, const std::string& jpeg, const QRectF& r, double radius) {
  const double k = scale() * devicePixelRatioF(); const QSize size(std::max(1, qRound(r.width() * k)), std::max(1, qRound(r.height() * k)));
  const QString at = key + QStringLiteral("|%1").arg(size.width());
  auto it = pics_.find(at);
  if (it == pics_.end()) {
    if (jpeg.empty()) return false;
    const QImage whole = QImage::fromData(reinterpret_cast<const uchar*>(jpeg.data()), int(jpeg.size()), "JPG");
    if (whole.isNull() || whole.width() > 4096 || whole.height() > 4096) return false;
    const QImage big = whole.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    if (pics_.size() > 160) pics_.clear();
    it = pics_.insert(at, QPixmap::fromImage(big.copy((big.width() - size.width()) / 2, (big.height() - size.height()) / 2, size.width(), size.height())));
  }
  p.save(); p.setRenderHint(QPainter::Antialiasing); p.setRenderHint(QPainter::SmoothPixmapTransform);
  QPainterPath path; path.addRoundedRect(r, radius, radius);
  QBrush b(it.value()); QTransform t; t.translate(r.x(), r.y()); t.scale(r.width() / size.width(), r.height() / size.height()); b.setTransform(t);
  p.fillPath(path, b); p.restore();
  return true;
}
void StagesPage::picture_of(QPainter& p, const stages::Card& c, const QRectF& r, double radius) {
  if (c.pic && picture(p, QString::fromStdString(c.id), stages::picture(c.id), r, radius)) return;
  fill_box(p, r.x(), r.y(), r.width(), r.height(), radius, pal().page); icon(p, I_BUILD, r.center().x() - 17, r.center().y() - 17, 34, pal().line_strong);
}
void StagesPage::bar(QPainter& p, const QRectF& r, int percent) {
  fill_box(p, r.x(), r.y(), r.width(), r.height(), 6, pal().page);
  if (percent > 0) fill_box(p, r.x(), r.y(), std::max(8.0, r.width() * percent / 100), r.height(), 6, pal().accent2);
  tx(p, L("Getting it..."), r.x(), r.y() + (r.height() - 17) / 2, theme::font(Face::F13b), pal().text, r.width(), Qt::AlignHCenter);
}

// The page's own left edge is the window's 244 on Windows: 28 here.
// A card is as wide as its column (launcher_skin_stages.inl): the columns share the page's whole width.
namespace {
constexpr double kStageCard = 232, kStageGap = 12;
double picture_h(double cw) { return (cw - 12) * 124 / 220; }
double card_h(double cw) { return picture_h(cw) + 126; }
}  // namespace
void StagesPage::card(QPainter& p, const stages::Card& s, int i, double x, double y, double cw) {
  const double ph = picture_h(cw), ch = card_h(cw), below = y + ph - 124;   // what is under the picture moves with it
  const auto& P = pal(); const QRectF whole(x, y, cw, ch);
  if (!whole.intersects(area_)) return;
  auto place_hit = [&](const QRectF& r, int act) { hit(r.intersected(area_), act, i); };
  fill_box(p, x, y, cw, ch, 10, P.raised); if (hot(S_CARD, i)) line_box(p, x, y, cw, ch, 10, P.accent);
  place_hit(whole, S_CARD);
  picture_of(p, s, QRectF(x + 6, y + 6, cw - 12, ph), 7);
  const QString tag = L10(q(stages::host_name(s.host))); const double tw = text_width(theme::font(Face::F12), tag) + 14;
  fill_box(p, x + 12, below + 106, tw, 18, 9, P.shell); tx(p, tag, x + 12, below + 107.5, theme::font(Face::F12), P.text2, tw, Qt::AlignHCenter);
  melee_text::draw(p, q(s.name), x + 12, below + 139, 21, Qt::white, cw - 24); tx(p, fill("by {}", q(s.by)), x + 12, below + 158, theme::font(Face::F12), P.dim, cw - 24);
  stars(p, x + 12, below + 180, 14, s.stars);
  if (s.votes) tx(p, QString::number(s.stars, 'f', 1) + QStringLiteral(" (%1)").arg(grouped(s.votes)), x + 102, below + 179.5, theme::font(Face::F12), P.text2);
  tx(p, s.reports ? fill("{} reports", grouped(s.reports)) : QStringLiteral("↓ ") + grouped(s.gets), x + 12, below + 179.5, theme::font(Face::F12), s.reports ? kLiveRed : P.dim, cw - 24, Qt::AlignRight);
  const QRectF b(x + 12, below + 207, cw - 24, 32); const int moving = stages::progress(s.id);
  if (moving >= 0) { bar(p, b, moving); return; }
  if (stages::installed(s.id)) outline_button(p, b, L("✓ Installed, play it"), true, S_GET, i);
  else frame_button(p, b, L("Get"), 20, S_GET, i);
  hits_.pop_back(); place_hit(b, S_GET);
}
void StagesPage::detail(QPainter& p, const stages::View& v, double W, double H) {
  const auto& P = pal(); const auto& d = v.detail; const auto& s = d.card; const QFont f12 = theme::font(Face::F12), f13 = theme::font(Face::F13);
  // A bigger window shows a bigger picture, as long as the two boxes under it still fit (launcher_skin_stages.inl).
  const double pw = std::max(470.0, std::min({W - 28 - 28 - 250, (H - 306) * 470 / 264, 960.0})), ph = pw * 264 / 470, tw = pw + 250;
  const double ix = 28 + pw + 14, ry = 80 + ph + 14, ay = ry + 110;   // the card beside the picture, Rate it, About
  outline_button(p, QRectF(28, 28, 74, 32), L("← Back"), false, S_BUTTON, B_BACK);
  melee_text::draw(p, q(s.name), 118, 30, 36, Qt::white, tw - 90, 12);
  if (!v.open_problem.empty()) { tx(p, L10(q(v.open_problem)), 28, 100, theme::font(Face::F15), P.text2, tw); return; }
  picture_of(p, s, QRectF(28, 80, pw, ph), 10);
  fill_box(p, ix, 80, 236, ph, 10, P.raised);
  tx(p, L("By"), ix + 18, 94, f12, P.dim); melee_text::draw(p, q(s.by), ix + 18, 111, 22, Qt::white, 200);
  stars(p, ix + 18, 142, 18, s.stars);
  tx(p, s.votes ? QString::number(s.stars, 'f', 1) + QStringLiteral("  (%1)").arg(grouped(s.votes)) : L("No ratings yet"), ix + 130, 143, f13, P.text2, 100);
  tx(p, s.gets == 1 ? L("1 download") : fill("{} downloads", grouped(s.gets)), ix + 18, 170, f13, P.text2);
  tx(p, fill("Base: {}", L10(q(stages::host_name(s.host)))), ix + 18, 189, f12, P.dim, 210);
  const bool have = stages::installed(s.id); const int moving = stages::progress(s.id);
  if (moving >= 0) bar(p, QRectF(ix + 16, 218, 204, 40), moving);
  else frame_button(p, QRectF(ix + 16, 218, 204, 40), have ? L("Play it") : L("Get"), 24, S_BUTTON, have ? B_PLAY : B_GET);
  double bx = ix + 16; const double bw = have ? 98 : 204;
  if (have) { outline_button(p, QRectF(bx, 266, bw, 30), L("Remove"), false, S_BUTTON, B_UNINSTALL); bx += 106; }
  if (d.can_remove) outline_button(p, QRectF(bx, 266, bw, 30), sure_ == B_TAKE_DOWN ? L("Sure?") : L("Delete"), sure_ == B_TAKE_DOWN, S_BUTTON, B_TAKE_DOWN);
  else if (!v.open_loading) outline_button(p, QRectF(bx, 266, bw, 30), sure_ == B_REPORT ? L("Sure?") : L("Report"), sure_ == B_REPORT, S_BUTTON, B_REPORT);
  if (sure_ == B_TAKE_DOWN && d.can_remove) tx(p, L("This deletes it for everyone."), ix + 18, 311, f12, kAmber, 210);
  else if (have) tx(p, L("✓ Installed. In the game: Custom stage."), ix + 18, 311, f12, kOk, 210);
  line_box(p, 28, ry, tw, 96, 10, P.line_strong);
  melee_text::draw(p, L("Rate it"), 46, ry + 16, 22, Qt::white);
  const bool may = v.signed_in && have && !d.mine && !v.open_loading;
  int lit = d.my_rating; for (int i = 1; i <= 5; ++i) if (may && hot(S_STAR, i)) lit = i;
  stars(p, 46, ry + 46, 30, lit);
  if (may) for (int i = 0; i < 5; ++i) hit(QRectF(46 + i * 33.0, ry + 44, 33, 34), S_STAR, i + 1);
  tx(p, d.my_rating ? fill("Your rating: {}", QString::number(d.my_rating)) : may ? L("Click a star.") : QString(), 224, ry + 53, f13, P.text2, 180);
  tx(p, d.mine ? L("This is your stage.") : !v.signed_in ? L("Connect YouGame to rate stages.") : v.approving ? L("Press Approve in your browser.") : !have ? L("Get it and play it, then rate it.") : v.needs_approval ? L("YouGame asks you to approve Stages once.") : L("You can change your rating any time."), 344, ry + 53, f12, P.dim, tw - 334, Qt::AlignRight);
  const double h = std::clamp(H - 6 - ay, 96.0, 190.0);
  line_box(p, 28, ay, tw, h, 10, P.line_strong);
  melee_text::draw(p, L("About"), 46, ay + 16, 22, Qt::white);
  const bool said = !d.about.empty();
  paragraph(p, said ? q(d.about) : v.open_loading ? QString() : L("Its maker wrote nothing about it."), QRectF(46, ay + 42, tw - 36, 36), said ? P.text2 : P.dim);
  if (h >= 104) paragraph(p, L("Online: if your opponent doesn't have this stage, their game gets it by itself before the match."), QRectF(46, ay + 82, tw - 36, h - 90), P.dim);
}
void StagesPage::upload(QPainter& p, const stages::View& v, double W, double H) {
  const auto& P = pal(); const QFont f12 = theme::font(Face::F12), f13 = theme::font(Face::F13); const auto& up = v.upload; using Step = stages::Upload::Step;
  p.fillRect(QRectF(0, 0, W, H + 1), QColor(10, 6, 14, 170)); hit(QRectF(0, 0, W, H), S_KEEP, 0);
  const double x = (W - 560) / 2, y = std::max(8.0, (H + 44 - 494) / 2 - 10), ix = x + 24; const bool sending = up.step == Step::Sending;
  fill_box(p, x, y, 560, 494, 12, P.page); line_box(p, x, y, 560, 494, 12, P.line_strong);
  melee_text::draw(p, L("Upload a stage"), ix, y + 18, 30, Qt::white);
  if (mine_.empty()) {
    paragraph(p, L("You haven't built a stage yet. In the game, open the Stage Builder and build one. It shows up here by itself."), QRectF(ix, y + 60, 512, 90), P.text2);
  } else {
    tx(p, L("Pick one of your stages:"), ix, y + 56, f13, P.text2);
    mine_area_ = QRectF(ix, y + 80, 236, 110); up_skip_ = std::clamp(up_skip_, 0, std::max(0, int(mine_.size()) - 3));
    for (int i = 0; i < 3 && i + up_skip_ < int(mine_.size()); ++i) {
      const int n = i + up_skip_; const bool on = n == up_pick_; const QRectF r(ix, y + 80 + i * 36, 236, 31);
      fill_box(p, r.x(), r.y(), 236, 31, 7, on ? P.accent2 : hot(S_PICK, n) ? P.raised : P.shell); line_box(p, r.x(), r.y(), 236, 31, 7, P.line_strong);
      tx(p, mine_[n].unnamed ? L10(q(mine_[n].name)) : q(mine_[n].name), ix + 12, r.y() + 7, f13, on ? QColor(Qt::white) : P.text2, 212);
      if (!sending) hit(r, S_PICK, n);
    }
    if (mine_.size() > 3) { const double th = std::max(24.0, 103.0 * 3 / mine_.size()); fill_box(p, ix + 240, y + 80, 4, 103, 2, P.soft_shell); fill_box(p, ix + 240, y + 80 + (103 - th) * up_skip_ / (mine_.size() - 3), 4, th, 2, P.dim); }
    const QRectF pic(x + 276, y + 80, 260, 146);
    if (up.jpeg.empty() || !picture(p, QStringLiteral("up%1.%2").arg(up_pick_).arg(up.jpeg.size()), up.jpeg, pic, 8)) {
      fill_box(p, pic.x(), pic.y(), 260, 146, 8, P.shell);
      tx(p, up.step == Step::Picture ? L("Taking its picture...") : up_pick_ < 0 ? QString() : L("No picture"), pic.x(), y + 145, f13, P.dim, 260, Qt::AlignHCenter);
    }
    tx(p, L("The picture is taken in the game by itself."), pic.x(), y + 232, f12, P.dim, 262);
    tx(p, L("Name"), ix, y + 204, f12, P.dim); line_box(p, ix, y + 222, 236, 32, 7, P.line_strong);
    tx(p, L("About it (optional)"), ix, y + 268, f12, P.dim); line_box(p, ix, y + 286, 512, 64, 7, P.line_strong);
    QString line; QColor c = P.text2;
    if (up_pick_ >= 0 && up_pick_ < int(mine_.size()) && !mine_[up_pick_].problem.empty()) line = L10(q(mine_[up_pick_].problem)), c = kAmber;
    else if (up.step == Step::Picture) line = L("The game is trying your stage out. This can take half a minute.");
    else if (sending) line = fill("Uploading... {}%", QString::number(up.percent));
    else if (!up.note.empty()) line = L10(q(up.note)), c = kAmber;
    else if (up.checked) line = L("✓ Checked: the game loads it."), c = kOk;
    tx(p, line, ix, y + 366, f13, c, 512);
    tx(p, L("Everyone will see it under your YouGame name. You can delete it any time."), ix, y + 388, f12, P.dim, 512);
  }
  place(name_, QRectF(ix + 9, y + 226, 218, 24), !mine_.empty()); place(about_, QRectF(ix + 6, y + 289, 500, 58), !mine_.empty());
  const bool ready = up_pick_ >= 0 && !up.blocked && (up.step == Step::Ready || up.step == Step::Failed);
  outline_button(p, QRectF(x + 280, y + 436, 110, 38), mine_.empty() ? L("Close") : L("Cancel"), false, S_BUTTON, B_UP_CANCEL);
  if (!mine_.empty()) frame_button(p, QRectF(x + 400, y + 436, 136, 38), L("Upload"), 23, S_BUTTON, B_UP_GO, !ready);
}

void StagesPage::paintEvent(QPaintEvent*) {
  QPainter p(this); const double f = scale(); p.scale(f, f);
  const auto& P = pal(); const double W = width() / f, H = height() / f, right = W - 28; const auto v = stages::view();
  hits_.clear();
  if (named_ != int(v.signed_in)) {   // signed in or out while the page is open: what is mine, and what I may do, is asked again
    if (named_ >= 0 && !up_open_) QTimer::singleShot(0, this, [this, id = v.open ? v.detail.card.id : std::string()] { load(); if (!id.empty()) stages::open(id); });
    named_ = v.signed_in;
  }
  if (up_open_ && v.upload.step == stages::Upload::Step::Done) { up_open_ = false; tab_ = int(stages::Tab::Mine); QTimer::singleShot(0, this, [] { stages::upload_close(); }); }
  ids_.clear(); for (const auto& c : v.cards) ids_.push_back(c.id);
  if (!up_open_) { place(name_, {}, false); place(about_, {}, false); }
  if (v.open && !up_open_) { place(search_, {}, false); area_ = {}; detail(p, v, W, H); return; }
  melee_text::draw(p, L("Stages"), 28, 24.1, 46, Qt::white, 0, 12);
  frame_button(p, QRectF(right - 190, 21, 190, 44), L("Upload a stage"), 24, S_BUTTON, B_UPLOAD);
  {   // whether the game loads the custom stage an opponent picks (launcher_skin_stages.inl)
    const QString words = L("Opponents' stages"); const QFont f13 = theme::font(Face::F13);
    const bool on = core::settings::options().custom_stages != launcher::custom_stages::kOff, lit = hot(S_BUTTON, B_OPPONENTS);
    const double sx = right - 202 - 34, x = sx - 8 - text_width(f13, words);
    tx(p, words, x, 34, f13, lit ? P.text : P.text2);
    fill_box(p, sx, 35, 28, 16, 8, on ? P.accent : P.line_strong); theme::dot(p, sx + (on ? 20 : 8), 43, 12, Qt::white);
    hit(QRectF(x - 6, 28, sx + 34 - x, 30), S_BUTTON, B_OPPONENTS);
  }
  static const char* tabs[] = {"Popular", "New", "Top rated", "Mine", "Reported"}; double x = 28;
  for (int i = 0; i < (v.moderator ? 5 : 4); ++i) {
    const double w = text_width(theme::font(Face::F13b), L(tabs[i])) + 26; const bool on = i == tab_;
    if (on) fill_box(p, x, 82, w, 30, 15, P.accent2); else { if (hot(S_TAB, i)) fill_box(p, x, 82, w, 30, 15, P.raised); line_box(p, x, 82, w, 30, 15, P.line_strong); }
    tx(p, L(tabs[i]), x, 88.5, theme::font(Face::F13b), on ? QColor(Qt::white) : P.text2, w, Qt::AlignHCenter); hit(QRectF(x, 82, w, 30), S_TAB, i); x += w + 8;
  }
  fill_box(p, right - 220, 82, 220, 30, 7, P.page); line_box(p, right - 220, 82, 220, 30, 7, P.line_strong); icon(p, I_SEARCH, right - 211, 89, 16, P.dim);
  place(search_, QRectF(right - 190, 85, 182, 24), !up_open_);
  const double top = 126, view_h = H - top; area_ = QRectF(26, top, right - 24, view_h);
  const int cols = std::max(1, int((right - 28 + kStageGap) / (kStageCard + kStageGap))), rows = (int(v.cards.size()) + cols - 1) / cols;
  const double cw = (right - 28 - (cols - 1) * kStageGap) / cols, pitch = card_h(cw) + kStageGap;
  scroll_max_ = std::max(0.0, rows * pitch - kStageGap - view_h); scroll_ = std::clamp(scroll_, 0.0, scroll_max_);
  const bool mine = tab_ == int(stages::Tab::Mine);
  const QString middle = !v.problem.empty() ? L10(q(v.problem)) : !v.cards.empty() ? QString() : v.loading ? L("Loading stages...") :
      mine ? (!v.signed_in ? L("Connect YouGame to see your stages.") : v.approving ? L("Press Approve in your browser.") : v.needs_approval ? L("YouGame asks you to approve Stages once.") : L("You haven't uploaded a stage yet.")) : !v.query.empty() ? L("No stage with that name or creator.") : L("No stages here yet. Upload the first one.");
  if (!middle.isEmpty()) {
    tx(p, middle, 28, top + 90, theme::font(Face::F15), P.text2, right - 28, Qt::AlignHCenter);
    if (!v.problem.empty()) outline_button(p, QRectF((28 + right) / 2 - 55, top + 122, 110, 32), L("Try again"), false, S_BUTTON, B_RETRY);
    else if (mine && !v.signed_in) outline_button(p, QRectF((28 + right) / 2 - 75, top + 122, 150, 32), L("Connect YouGame"), true, S_BUTTON, B_CONNECT);
    else if (mine && v.needs_approval && !v.approving) outline_button(p, QRectF((28 + right) / 2 - 75, top + 122, 150, 32), L("Approve"), true, S_BUTTON, B_APPROVE);
  } else {
    p.save(); p.setClipRect(area_);
    for (int i = 0; i < int(v.cards.size()); ++i) card(p, v.cards[i], i, 28 + (i % cols) * (cw + kStageGap), top + (i / cols) * pitch - scroll_, cw);
    p.restore();
    if (scroll_max_ > 0) { const double th = std::max(24.0, view_h * view_h / (scroll_max_ + view_h)); fill_box(p, right + 8, top, 4, view_h, 2, P.soft_shell); fill_box(p, right + 8, top + (view_h - th) * scroll_ / scroll_max_, 4, th, 2, P.dim); }
    if (!v.loading && int(v.cards.size()) < v.total && scroll_ > scroll_max_ - 300) QTimer::singleShot(0, this, [] { stages::more(); });
  }
  if (up_open_) upload(p, v, W, H);
}

void StagesPage::pick(int n) {
  if (n < 0 || n >= int(mine_.size())) return;
  up_pick_ = n; stages::upload_close(); name_->setText(mine_[n].unnamed ? QString() : q(mine_[n].name).left(32));
  if (mine_[n].problem.empty()) stages::prepare(mine_[n]);
}
void StagesPage::trigger(int act, int arg) {
  const auto v = stages::view(); const std::string id = v.detail.card.id; const int sure = std::exchange(sure_, -1);
  auto say = [this](const char* s) { if (on_say) on_say(L(s)); };
  auto play = [&] { say("In the game: VS Mode, then Custom stage on the stage select."); if (on_play) on_play(); };
  if (act == S_TAB) { tab_ = arg; load(); }
  else if (act == S_CARD) { if (arg >= 0 && arg < int(ids_.size())) stages::open(ids_[arg]); }
  else if (act == S_GET) { if (arg >= 0 && arg < int(ids_.size())) { if (stages::installed(ids_[arg])) play(); else stages::get(ids_[arg]); } }
  else if (act == S_STAR) stages::rate(id, arg);
  else if (act == S_PICK) pick(arg);
  else if (act == S_BUTTON) switch (arg) {
    case B_BACK: stages::close(); break;
    case B_PLAY: play(); break;
    case B_GET: stages::get(id); break;
    case B_UNINSTALL: stages::uninstall(id); break;
    case B_REPORT: if (!v.signed_in) say("Connect YouGame to report a stage."); else if (sure == B_REPORT) stages::report(id); else sure_ = B_REPORT; break;
    case B_TAKE_DOWN: if (sure == B_TAKE_DOWN) stages::take_down(id); else sure_ = B_TAKE_DOWN; break;
    case B_RETRY: load(); break;
    case B_APPROVE: stages::approve(); break;
    case B_CONNECT: if (on_connect) on_connect(); break;
    case B_OPPONENTS: if (on_opponents) on_opponents(); break;
    case B_UPLOAD:
      if (!v.signed_in) { say("Connect YouGame to upload a stage."); if (on_connect) on_connect(); break; }
      if (v.needs_approval) { stages::approve(); break; }
      mine_ = stages::exported(); up_open_ = true; up_pick_ = -1; up_skip_ = 0; stages::upload_close(); name_->clear(); about_->clear();
      if (!mine_.empty()) pick(0);
      break;
    case B_UP_CANCEL: up_open_ = false; stages::upload_close(); break;
    case B_UP_GO: if (up_pick_ >= 0 && up_pick_ < int(mine_.size())) stages::send(mine_[up_pick_], name_->text().toStdWString(), about_->toPlainText().toStdWString()); break;
  }
  update();
}
void StagesPage::mouseMoveEvent(QMouseEvent* e) {
  const QPointF m = e->position() / scale(); int act = -1, arg = 0;
  for (int i = int(hits_.size()) - 1; i >= 0; --i) if (hits_[i].r.contains(m)) { act = hits_[i].act; arg = hits_[i].arg; break; }
  setCursor(act >= 0 && act != S_KEEP ? Qt::PointingHandCursor : Qt::ArrowCursor);
  if (act != hot_act_ || arg != hot_arg_) { hot_act_ = act; hot_arg_ = arg; update(); }
}
void StagesPage::leaveEvent(QEvent*) { if (hot_act_ != -1) { hot_act_ = -1; update(); } }
void StagesPage::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  const QPointF m = e->position() / scale();
  for (int i = int(hits_.size()) - 1; i >= 0; --i) if (hits_[i].r.contains(m)) { const Hit h = hits_[i]; if (h.act != S_KEEP) trigger(h.act, h.arg); return; }
}
void StagesPage::wheelEvent(QWheelEvent* e) {
  const QPointF m = e->position() / scale(); const int dy = e->angleDelta().y();
  if (up_open_) { if (mine_area_.contains(m) && dy) up_skip_ = std::clamp(up_skip_ - (dy > 0 ? 1 : -1), 0, std::max(0, int(mine_.size()) - 3)); }
  else if (area_.contains(m)) scroll_ = std::clamp(scroll_ - dy * 90.0 / 120, 0.0, scroll_max_);
  update();
}

}  // namespace pages
