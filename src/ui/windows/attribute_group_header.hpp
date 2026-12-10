#pragma once

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtCore/QVariant>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QAbstractScrollArea>
#include <QtWidgets/QFrame>
#include <QtWidgets/QLabel>
#include <QtWidgets/QScrollBar>
#include <algorithm>

namespace vecto::ui::windows {

// The layout reserves two pixels, but the visible rule belongs to the panel.
// This lets it cross nested form margins without moving or resizing any fields.
// A rule separates sections, so the first one on a page (nothing but tab bars
// above it) draws nothing: every page meets its tab bar the same way.
class AttributeSectionDivider final : public QFrame {
 public:
  explicit AttributeSectionDivider(QWidget* parent = nullptr);
  ~AttributeSectionDivider() override;

 protected:
  bool event(QEvent* event) override;
  bool eventFilter(QObject*, QEvent* event) override;
  void paintEvent(QPaintEvent* event) override;

 private:
  static bool affects_position(QEvent::Type type);
  void queue_sync();
  void sync();
  [[nodiscard]] bool leads_content(const QWidget* host) const;
  QList<QPointer<QWidget>> ancestors_;
  QPointer<QFrame> rule_;
  bool queued_{};
  bool leading_{};
};

class AttributeGroupTitle final : public QLabel {
 public:
  explicit AttributeGroupTitle(const QString& title, QWidget* parent = nullptr);

 protected:
  void resizeEvent(QResizeEvent* event) override;

 private:
  AttributeSectionDivider* divider_;
};

}  // namespace vecto::ui::windows
