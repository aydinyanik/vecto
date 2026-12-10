#pragma once

#include "menu_button.hpp"
#include "command_search_popup.hpp"
#include "ui_theme.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtCore/QHash>
#include <QtGui/QHelpEvent>
#include <QtGui/QScreen>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QScrollBar>

namespace vecto::ui::windows {

// Only visible rows resolve specimen fonts. Catalog filtering never shapes text.
class FontFamilyDelegate final : public QStyledItemDelegate {
 public:
  explicit FontFamilyDelegate(QObject* parent);
  int pixels{20};
  QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override;
  void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override;
 private:
  const std::array<QIcon,2> stars_{command_search_star_icon(false),command_search_star_icon(true)};
};

class FontFamilyPopup final : public QFrame {
 public:
  explicit FontFamilyPopup(QWidget* parent);
  std::function<void(const QString&)> preview;
  std::function<bool(const QString&)> commit;
  std::function<void()> cancel;
  std::function<QString(const QString&)> describe_weights;
  std::function<bool(const QString&)> has_variable_weights;
  QLineEdit* search{};
  QListWidget* list{};

  void open(QWidget& trigger, QStringList families, QSet<QString> used, const QString& current);
 protected:
  void hideEvent(QHideEvent* e) override;
  void keyPressEvent(QKeyEvent* e) override;
  bool eventFilter(QObject* object,QEvent* e) override;
 private:
  void queue(QListWidgetItem* item);
  void restore();
  void accept(const QString& family);
  void toggle(QListWidgetItem* item);
  bool matches_weight_filter(const QString& family);
  void rebuild(const QString& preserve={});
  void update_recent_panel();
  QStringList families_,favorites_,recents_;
  QHash<QString,QString> weight_descriptions_;
  QHash<QString,bool> variable_weights_;
  QSet<QString> used_;
  QString current_,pending_,previewed_;
  QButtonGroup *filters_{},*weight_filters_{},*sizes_{};
  QToolButton* recent_{};
  QPushButton* empty_{};
  QLabel *footer_{},*recent_count_{},*recent_empty_{};
  FontFamilyDelegate *delegate_{},*recent_delegate_{};
  QListWidget *recent_list_{},*active_list_{};
  QTimer preview_timer_;
};
} // namespace vecto::ui::windows
