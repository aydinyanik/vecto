#pragma once
#include "drawing_thumbnails.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/drawing_sheet.hpp"

#include <QtWidgets/QWidget>
#include <array>
#include <functional>
#include <optional>
#include <vector>

class QHBoxLayout;
class QShortcut;
class QToolButton;

namespace vecto::ui::windows {
class TimelineVisibilityTable;

// Lip-sync strip of the first selected chart layer (docs/features/painting-and-animation.md section 6).
class MouthChartBar final : public QWidget {
 public:
  MouthChartBar(core::EditorServices& editor, TimelineVisibilityTable& table,
                std::function<void(core::ActionResult)> command, std::function<bool()> available,
                QWidget* shortcut_scope, QWidget* parent);
  void refresh();

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  [[nodiscard]] std::optional<core::Uuid> chart_layer() const;
  void rebuild();
  void update_icons();
  void place(std::size_t index, std::int32_t frame, bool advance);

  core::EditorServices& editor_;
  TimelineVisibilityTable& table_;
  std::function<void(core::ActionResult)> command_;
  std::function<bool()> available_;
  DrawingThumbnails thumbnails_;
  QHBoxLayout* chips_layout_{};
  std::vector<QToolButton*> chips_;
  std::array<QShortcut*, 10> keys_{};
  core::Uuid layer_;
  std::optional<core::MouthChart> shown_;
};
}  // namespace vecto::ui::windows
