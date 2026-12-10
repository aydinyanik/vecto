#pragma once
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/editorial_intent.hpp"

#include <QtWidgets/QWidget>
#include <functional>
#include <optional>

namespace vecto::ui::windows {
class TimelineVisibilityTable;

// Asks for a marker's bookmark name or dialogue note; false when cancelled.
bool edit_marker_note(QWidget* parent, core::EditorialMarker& marker);

// Transparent marker overlay within the Dope Sheet's frame ruler. Left input
// belongs to the ruler; a selective filter handles only marker MMB/context input.
class TimelineMarkerStrip final : public QWidget {
 public:
  TimelineMarkerStrip(core::EditorServices& editor, TimelineVisibilityTable& table,
                      std::function<void(core::ActionResult)> command, std::function<bool()> available, QWidget* parent);
  void refresh();
  void add_at_playhead();
  // A middle press at this global point starts a marker move or resize, not a time pan.
  [[nodiscard]] bool takes_middle_press(QPointF global) const;

 protected:
  bool event(QEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void contextMenuEvent(QContextMenuEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
  void hideEvent(QHideEvent* event) override;

 private:
  struct Span {
    std::int32_t start{}, frames{};
  };
  struct Drag {
    core::EditorialMarker marker;
    std::int32_t press_frame{};
    bool resize{};
    Span shown;
  };
  [[nodiscard]] Span span(const core::EditorialMarker& marker) const;
  [[nodiscard]] double frame_at(double x) const;
  [[nodiscard]] double grid_left() const;
  [[nodiscard]] QRectF marker_rect(Span span, double left) const;
  // On a note's right end, which drags its length.
  [[nodiscard]] bool on_end(const core::EditorialMarker& marker, QPointF point) const;
  [[nodiscard]] const core::EditorialMarker* marker_at(QPointF point) const;
  [[nodiscard]] const std::vector<core::EditorialMarker>* markers() const;
  void commit(core::EditorialMarker marker, Span span);
  void add_at_frame(std::int32_t frame);

  core::EditorServices& editor_;
  TimelineVisibilityTable& table_;
  std::function<void(core::ActionResult)> command_;
  std::function<bool()> available_;
  std::optional<core::Uuid> selected_;
  std::optional<Drag> drag_;
};
}  // namespace vecto::ui::windows
