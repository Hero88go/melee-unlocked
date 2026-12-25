// The Mods page (Windows launcher_mods.inl paint_page, refresh_window, draw_item): one card per catalog mod with its
// check, name, latest version, credits, state and status lines, progress bar and its five buttons (Get / Play / Cancel,
// Update / Add file..., Remove, On / Off, Choose skins), then the drop note and Open Mods folder, Use it where it is and
// Refresh, and Custom stages, which turns the page into the curated stages' view (Get / Update, Remove). Painted in Windows' layout units from the page's own left edge (the panel beside the sidebar).
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../../core/launcher_core.h"

#include <QRectF>
#include <QVector>
#include <QWidget>

#include <vector>

namespace pages {

class ModsPage : public QWidget {
  Q_OBJECT
 public:
  explicit ModsPage(QWidget* parent = nullptr);
  void refresh();   // from the window's tick
  void shown();     // the page was opened: scan again (mods copied in while it was closed)

 protected:
  void paintEvent(QPaintEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void leaveEvent(QEvent*) override;
  void wheelEvent(QWheelEvent*) override;

 private:
  enum Footer { F_FOLDER = -1, F_LINK = -2, F_REFRESH = -3, F_STAGES = -4 };
  struct Hit { QRectF r; int card; int slot; bool enabled; };
  int visible_rows() const;
  void act(int card, int slot);
  const Hit* hit_at(const QPointF& pos) const;
  std::vector<core::mods::Card> cards_;
  QVector<Hit> hits_;
  int top_ = 0;
  bool stages_ = false;   // the Custom stages view (core::stages) instead of the mods
  int hot_card_ = -100, hot_slot_ = -1, pressed_card_ = -100, pressed_slot_ = -1;
};

}  // namespace pages
