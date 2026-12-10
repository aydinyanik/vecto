#pragma once

#include "attribute_group_header.hpp"

#include <QtGui/QDropEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QApplication>
#include <QtWidgets/QFrame>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

class QMimeData;

namespace vecto::core {
struct EffectSelection;
}

namespace vecto::ui::windows {

// Marks every drag from the Appearance list; the data names the dragged effects
// ("<definition> <effect>" per line), and is empty when other rows are dragged too.
inline constexpr char kAppearanceRowsMime[] = "application/x-vecto-appearance-rows";
[[nodiscard]] std::vector<core::EffectSelection> appearance_drag_effects(const QMimeData* mime);

enum class AppearanceRowCommand : std::uint8_t {
  none, copy, paste, duplicate, remove, make_unique, remove_style
};

class AppearanceRowContextPopup final : public QFrame {
 public:
  AppearanceRowContextPopup(QWidget* owner, QString role,
                            std::function<void(AppearanceRowCommand)> selected);

  ~AppearanceRowContextPopup() override;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void addAction(QVBoxLayout* layout, const QString& text, AppearanceRowCommand command);

  void addSeparator(QVBoxLayout* layout);

  QPointer<QWidget> owner_;
  std::function<void(AppearanceRowCommand)> selected_;
  inline static QPointer<AppearanceRowContextPopup> active_popup_;
};

// Disposable Appearance-stack view. The callback performs the authoritative
// document reorder; the widget never treats its transient visual order as state.
class AppearanceRowsList final : public QListWidget {
 public:
  using DropRequested = std::function<bool(QListWidgetItem*, std::size_t)>;
  // (target, after, inside, copy): Alt-drops copy the selected effects.
  std::function<bool(QListWidgetItem*, bool, bool, bool)> effectsDropRequested;
  std::function<void(QListWidgetItem*)> inspectRequested;

  explicit AppearanceRowsList(QWidget* parent = nullptr);

  void setDropRequested(DropRequested callback);

  void addStyleDivider();

  static void setRowPresentation(QListWidgetItem* row, QString name, QString icon,
                                 int depth, bool enabled, QString detail = {});

  void syncRowControls();

  void showContextMenu(const QPoint& position,
                       std::function<void(AppearanceRowCommand)> selected);

 protected:
  void resizeEvent(QResizeEvent* event) override;

  void mousePressEvent(QMouseEvent* event) override;

  void dropEvent(QDropEvent* event) override;

  [[nodiscard]] QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override;

 private:
  // Makes a right-clicked row current; a row inside the selection keeps the selection.
  void setContextRow(QListWidgetItem* row);

  DropRequested drop_requested_;
  std::vector<AttributeSectionDivider*> style_dividers_;
  std::vector<QToolButton*> inspect_buttons_;
};

}  // namespace vecto::ui::windows
