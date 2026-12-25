// SPDX-License-Identifier: GPL-2.0-or-later
#include "ModsPage.h"

#include "../MeleeText.h"
#include "../SkinPaint.h"
#include "../Theme.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QUrl>
#include <QWheelEvent>

#include <algorithm>

namespace pages {
using namespace theme;
using core::mods::Slot;
using core::mods::Tone;

namespace {
constexpr double kPad = 20, kHeader = 80, kCardH = 126, kCardGap = 8, kFooter = 84;
const QColor kClassicOk(0x5A, 0xC8, 0x8A), kClassicWarn(0xE5, 0xA8, 0x4A), kCheckInk(0x0E, 0x1A, 0x14);
QColor field() { return darker(pal().page, 0.72); }
QColor tone(Tone t) {
  const auto& P = pal();
  switch (t) {
    case Tone::Text: return P.text;
    case Tone::Faint: return P.dim;
    case Tone::Ok: return kClassicOk;
    case Tone::Warn: return kClassicWarn;
    default: return P.text2;
  }
}
QString q(const std::string& s) { return QString::fromStdString(s); }
void line(QPainter& p, const QString& s0, const QRectF& r, double px, const QColor& c, Qt::Alignment a = Qt::AlignLeft) {
  QString s = L10(s0);
  if (s == s0 && s0.startsWith(QStringLiteral("Latest "))) {   // Windows: "Latest {version}"
    const QString t = L10(QStringLiteral("Latest {version}"));
    if (t != QStringLiteral("Latest {version}")) s = QString(t).replace(QStringLiteral("{version}"), s0.mid(7));
  }
  const QFont f = font_px(px, QFont::Normal);
  p.save();
  p.setFont(f);
  p.setPen(c);
  p.drawText(r, int(a | Qt::AlignVCenter) | Qt::TextSingleLine, QFontMetricsF(f).elidedText(s, Qt::ElideRight, r.width()));
  p.restore();
}
void tick_path(QPainter& p, const QPointF& a, const QPointF& b, const QPointF& c, const QColor& col) {
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(col, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  QPainterPath path(a);
  path.lineTo(b);
  path.lineTo(c);
  p.drawPath(path);
  p.restore();
}
// draw_check(): an 18 px circle, filled green with a tick when installed, a faint ring when not.
void check(QPainter& p, double x, double y, bool on) {
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  if (!on) {
    p.setPen(QPen(pal().dim, 1));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QRectF(x + 0.5, y + 0.5, 17, 17));
    p.restore();
    return;
  }
  p.setPen(Qt::NoPen);
  p.setBrush(kClassicOk);
  p.drawEllipse(QRectF(x, y, 18, 18));
  p.restore();
  tick_path(p, {x + 5, y + 9}, {x + 8, y + 12}, {x + 13, y + 6}, kCheckInk);
}
// draw_external_tool(): a ring with an arrow out of it.
void external_mark(QPainter& p, double x, double y, const QColor& ink) {
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(ink, 1));
  p.setBrush(Qt::NoBrush);
  p.drawEllipse(QRectF(x + 0.5, y + 0.5, 17, 17));
  p.drawLine(QPointF(x + 6, y + 12), QPointF(x + 13, y + 5));
  p.drawLine(QPointF(x + 8, y + 5), QPointF(x + 13, y + 5));
  p.drawLine(QPointF(x + 13, y + 5), QPointF(x + 13, y + 11));
  p.restore();
}
}  // namespace

ModsPage::ModsPage(QWidget* parent) : QWidget(parent) {
  setMouseTracking(true);
  setAccessibleName(L10(QStringLiteral("Mods")));
}

void ModsPage::shown() {
  core::mods::rescan();
  core::stages::refresh();
  refresh();
}
void ModsPage::refresh() {
  cards_ = stages_ ? core::stages::cards() : core::mods::cards();
  update();
}
int ModsPage::visible_rows() const {
  return std::max(1, int((height() - kHeader - kFooter + kCardGap) / (kCardH + kCardGap)));
}

void ModsPage::paintEvent(QPaintEvent*) {
  QPainter p(this);
  p.setRenderHint(QPainter::TextAntialiasing);
  hits_.clear();
  const auto& P = pal();
  const double W = width(), H = height();
  melee_text::draw(p, stages_ ? L10(QStringLiteral("Custom stages")) : L10(QStringLiteral("Mods")), kPad - 4, 22.1, 46,
                   Qt::white, 0, 12);
  line(p, stages_ ? L10(QStringLiteral("Stage Builder stages picked for Melee Unlocked. Get puts one in Mods/StageBuilder/imports."))
                  : L10(QStringLiteral("Get downloads each mod from its official release and builds it from your own Melee disc.")),
       QRectF(kPad, 57, W - 2 * kPad, 16), 11, P.text2);
  const int shown = visible_rows();
  top_ = std::clamp(top_, 0, std::max(0, int(cards_.size()) - shown));
  auto button = [&](const core::mods::Button& b, const QRectF& r, int card, int slot) {
    if (!b.shown) return;
    const bool down = pressed_card_ == card && pressed_slot_ == slot && hot_card_ == card && hot_slot_ == slot;
    skin::button(p, r, q(b.label), b.accent && b.enabled, down, !b.enabled);
    hits_.push_back({r, card, slot, b.enabled});
  };
  for (int slot = 0; slot < shown && top_ + slot < int(cards_.size()); ++slot) {
    const int i = top_ + slot;
    const auto& c = cards_[size_t(i)];
    const QRectF card(kPad, kHeader + slot * (kCardH + kCardGap), W - 2 * kPad, kCardH);
    fill_box(p, card.x(), card.y(), card.width(), card.height(), 10, P.raised);
    line_box(p, card.x(), card.y(), card.width(), card.height(), 10, P.line_strong);
    const double x = card.x(), y = card.y(), text_w = card.right() - 16 - 100 - (x + 44);
    if (c.external) {
      external_mark(p, x + 16, y + 14, P.text2);
      line(p, L10(QStringLiteral("External tool")), QRectF(card.right() - 116, y + 12, 100, 28), 11, P.text2, Qt::AlignRight);
    } else check(p, x + 16, y + 14, c.check);
    // The name in Melee's font, then "Latest ..." beside it.
    const QString name = q(c.name);
    melee_text::draw(p, name, x + 44, y + 12, 19, Qt::white, text_w);
    const double name_w = std::min(text_w, melee_text::width(name, 19));
    if (!c.latest.empty() && x + 44 + name_w + 8 < x + 44 + text_w)
      line(p, q(c.latest), QRectF(x + 44 + name_w + 8, y + 10, text_w - name_w - 8, 22), 11, P.dim);
    if (!c.credits.empty()) line(p, q(c.credits), QRectF(x + 44, y + 32, text_w, 16), 11, P.dim);
    line(p, q(c.state), QRectF(x + 44, y + 50, text_w, 18), 13, tone(c.state_tone));
    QRectF last(x + 44, y + 70, card.right() - 16 - (x + 44), 16);
    if (c.percent >= 0) {
      const QRectF track(x + 44, y + 86, text_w, 4);
      fill_box(p, track.x(), track.y(), track.width(), track.height(), 2, field());
      const double done = track.width() * std::clamp(c.percent, 0, 100) / 100.0;
      if (done > 4) fill_box(p, track.x(), track.y(), done, track.height(), 2, P.accent);
      last.setWidth(text_w);
    }
    line(p, q(c.line), last, 11, tone(c.line_tone));

    const double right = card.right() - 16, top = card.top();
    button(c.primary, QRectF(right - 308, top + 92, 124, 28), i, int(Slot::Primary));
    button(c.second, QRectF(right - 176, top + 92, 84, 28), i, int(Slot::Second));
    button(c.remove, QRectF(right - 84, top + 92, 84, 28), i, int(Slot::Remove));
    button(c.fifth, QRectF(right - 428, top + 92, 112, 28), i, int(Slot::Fifth));
    if (c.toggle.shown) {   // the On/Off switch: a 20 px box with a tick, its label to the left
      const QRectF r(right - 84, top + 12, 84, 28);
      const bool on = c.on, dis = !c.toggle.enabled;
      const QRectF box(r.right() - 20, r.y() + 4, 20, 20);
      fill_box(p, box.x(), box.y(), 20, 20, 4, on && !dis ? kClassicOk : field());
      line_box(p, box.x(), box.y(), 20, 20, 4, dis ? P.dim : on ? kClassicOk : P.line_strong);
      if (on) tick_path(p, {box.x() + 4, box.y() + 10}, {box.x() + 8, box.y() + 14}, {box.x() + 16, box.y() + 5}, dis ? P.dim : kCheckInk);
      line(p, q(c.toggle.label), QRectF(r.x(), r.y(), box.x() - 8 - r.x(), r.height()), 11,
           dis ? QColor(0x5C, 0x68, 0x7E) : on ? kClassicOk : P.text2, Qt::AlignRight);
      hits_.push_back({r, i, int(Slot::Toggle), c.toggle.enabled});
    }
  }
  // A scroll position mark when the cards do not all fit.
  if (int(cards_.size()) > shown) {
    const double track_h = shown * (kCardH + kCardGap) - kCardGap;
    const double thumb = std::max(24.0, track_h * shown / cards_.size());
    const double at = (track_h - thumb) * top_ / std::max(1, int(cards_.size()) - shown);
    fill_box(p, W - 12, kHeader, 4, track_h, 2, field());
    fill_box(p, W - 12, kHeader + at, 4, thumb, 2, P.line_strong);
  }
  // Footer: the drop note (or a drop's status, or the tools warning), then the folder buttons.
  Tone t = Tone::Faint;
  const QString note = L10(q(stages_ ? core::stages::footer(&t) : core::mods::footer(&t)));
  p.save();
  p.setFont(font_px(11, QFont::Normal));
  p.setPen(tone(t));
  p.drawText(QRectF(kPad, H - kFooter + 10, W - 2 * kPad, 30), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, note);
  p.restore();
  const bool idle = !core::game::playing();
  button({stages_ ? "Open stages folder" : "Open Mods folder", true, true, false}, QRectF(kPad, H - 42, 150, 30), F_FOLDER, 0);
  button({"Use it where it is", !stages_, idle, false}, QRectF(kPad + 158, H - 42, 150, 30), F_LINK, 0);
  // The stages' view has no "Use it where it is": Refresh and the view switch move up into its place.
  const double after = stages_ ? kPad + 158 : kPad + 316;
  button({"Refresh", true, true, false}, QRectF(after, H - 42, 100, 30), F_REFRESH, 0);
  // The two views of the page: the mods, and the curated custom stages (core::stages).
  button({stages_ ? "Back to mods" : "Custom stages", true, true, true}, QRectF(after + 108, H - 42, 140, 30), F_STAGES, 0);
}

void ModsPage::act(int card, int slot) {
  if (card == F_STAGES) {
    stages_ = !stages_;
    top_ = 0;
    if (stages_) core::stages::refresh();
    refresh();
    return;
  }
  if (card == F_FOLDER) {
    const QString dir = q(stages_ ? core::stages::folder() : core::mods::mods_dir());
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    return;
  }
  if (card == F_LINK) {
    const QString picked = QFileDialog::getOpenFileName(this, L10(QStringLiteral("Use it where it is")), QDir::homePath(),
                                                        L10(QStringLiteral("Mod disc (*.iso *.gcm)")));
    if (!picked.isEmpty()) core::mods::link_file(picked.toStdString());
    return;
  }
  if (card == F_REFRESH) {
    if (stages_) core::stages::refresh();
    else core::mods::rescan();
    refresh();
    return;
  }
  if (card < 0 || card >= int(cards_.size())) return;
  const auto& c = cards_[size_t(card)];
  if (stages_) {
    core::stages::press(c.id, Slot(slot));
    refresh();
    return;
  }
  if (Slot(slot) == Slot::Second && c.second.label == "Add file...") {
    // "Add file...": the downloaded patch zip, .xdelta or disc, installed as a drop is.
    const QString picked = QFileDialog::getOpenFileName(
        this, L10(QStringLiteral("Add file...")), QDir::homePath(),
        L10(QStringLiteral("Mod download (*.zip *.7z *.xdelta *.iso *.gcm *.rvz *.wia);;All files (*)")));
    if (!picked.isEmpty()) core::mods::install_file(picked.toStdString());
    return;
  }
  core::mods::press(c.id, Slot(slot));
  if (Slot(slot) == Slot::Primary && c.primary.label == "Play" && core::game::playing()) window()->showMinimized();
  refresh();
}

const ModsPage::Hit* ModsPage::hit_at(const QPointF& pos) const {
  for (const Hit& h : hits_)
    if (h.enabled && h.r.contains(pos)) return &h;
  return nullptr;
}
void ModsPage::mouseMoveEvent(QMouseEvent* e) {
  const Hit* h = hit_at(e->position());
  const int c = h ? h->card : -100, s = h ? h->slot : -1;
  if (c != hot_card_ || s != hot_slot_) {
    hot_card_ = c;
    hot_slot_ = s;
    setCursor(h ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
  }
}
void ModsPage::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  const Hit* h = hit_at(e->position());
  pressed_card_ = h ? h->card : -100;
  pressed_slot_ = h ? h->slot : -1;
  update();
}
void ModsPage::mouseReleaseEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  const Hit* h = hit_at(e->position());
  const int c = pressed_card_, s = pressed_slot_;
  pressed_card_ = -100;
  pressed_slot_ = -1;
  if (h && h->card == c && h->slot == s) act(c, s);
  update();
}
void ModsPage::leaveEvent(QEvent*) {
  hot_card_ = -100;
  hot_slot_ = -1;
  update();
}
void ModsPage::wheelEvent(QWheelEvent* e) {
  top_ -= e->angleDelta().y() / 120;
  top_ = std::clamp(top_, 0, std::max(0, int(cards_.size()) - visible_rows()));
  update();
}

}  // namespace pages
