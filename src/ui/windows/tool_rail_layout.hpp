#pragma once

#include <QtCore/QObject>
#include <QtCore/QSize>

class QPushButton;
class QWidget;

namespace vecto::ui::windows {

// Arranges tool buttons and swatches, wrapping horizontal rails to their width.
class ToolRailLayout final : public QObject {
 public:
  explicit ToolRailLayout(QWidget* rail);
  void setOrientation(Qt::Orientation orientation);
  void relayout(QWidget* swatches = nullptr);
  // Height of the vertical rail's lower edge covered by a sibling (the
  // timeline under a full-height dock host). Bottom tools stay above it.
  void setCoveredBottom(int pixels);
  [[nodiscard]] QSize contentSize() const;
  // Pages a vertical rail whose tools run past its uncovered height. The page
  // buttons appear only while tools are hidden that way.
  void pageBy(int direction);
  [[nodiscard]] QPushButton* pageUpButton() const noexcept { return page_up_; }
  [[nodiscard]] QPushButton* pageDownButton() const noexcept { return page_down_; }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  QWidget* rail_;
  QWidget* swatches_{};
  Qt::Orientation orientation_{Qt::Vertical};
  int covered_bottom_{};
  // Vertical scroll offset of the tools while the rail overflows.
  int scroll_{};
  int max_scroll_{};
  int page_step_{};
  QPushButton* page_up_{};
  QPushButton* page_down_{};
  bool laying_out_{};
};

}  // namespace vecto::ui::windows
