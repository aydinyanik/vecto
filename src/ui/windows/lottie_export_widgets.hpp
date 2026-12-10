#pragma once
#include "vecto/application/lottie_export.hpp"
#include "vecto/application/lottie_preview.hpp"
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QTreeWidget>

class QLabel;

namespace vecto::ui::windows::lottie_ui {
inline constexpr int breadcrumb_role=Qt::UserRole+10;
inline constexpr int status_role=Qt::UserRole+11;
inline constexpr int size_fraction_role=Qt::UserRole+12;
inline constexpr int status_icon_role=Qt::UserRole+13;
QString theme();
QString status_text(application::LottieStatus);
QString status_text(const application::LottieRow&);
QColor status_color(application::LottieStatus);
QIcon status_icon(application::LottieStatus,qreal dpr=1.);
void set_status_label_color(QLabel&,application::LottieStatus,bool outline=false);
void set_status_label_icon(QLabel&,application::LottieStatus);
void refresh_theme(QWidget&);
// The browser viewer's chrome in the active interface theme.
application::LottieViewerTheme viewer_theme();
QIcon source_icon(const core::Document&,const application::LottieRow&,QSize size,qreal dpr);
QString byte_text(std::size_t bytes);
// Transfer-size measurement of a candidate: zlib level-9 deflate of the JSON in a
// gzip frame, plus sidecar PNG bytes (already compressed). Not an output option.
inline constexpr const char* transfer_method="gzip-equivalent deflate level 9";
std::size_t transfer_bytes(const application::LottieCandidate&);
class Tree final : public QTreeWidget {
 public:
  explicit Tree(QWidget* parent):QTreeWidget(parent) {}
 protected:
  void drawBranches(QPainter*,const QRect&,const QModelIndex&) const override;
};
class RowDelegate final : public QStyledItemDelegate {
 public:
  RowDelegate(bool hierarchy,QObject* parent):QStyledItemDelegate(parent),hierarchy_(hierarchy) {}
  void paint(QPainter*,const QStyleOptionViewItem&,const QModelIndex&) const override;
  QSize sizeHint(const QStyleOptionViewItem&,const QModelIndex&) const override;
 private:
  bool hierarchy_{};
};
} // namespace vecto::ui::windows::lottie_ui
