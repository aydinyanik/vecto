#pragma once

#include "timeline_ruler_ticks.hpp"
#include "vecto/core/editor_types.hpp"
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QStyleOptionHeader>

namespace vecto::ui::windows {
class TimelineFrameHeader final : public QHeaderView {
 public:
  explicit TimelineFrameHeader(core::EditorServices& editor, QWidget* parent);

  double frameWidth() const;
  double frameOffset() const;
  void setFrameGeometry(double width, double offset);
  double frameAt(double x) const;
  double frameX(double frame) const;

  double labelStep() const;

 protected:
  void paintEvent(QPaintEvent*) override;

 private:
  double labelMargin() const;
  core::EditorServices& editor_;
  double frame_width_{28}, frame_offset_{};
};
}  // namespace vecto::ui::windows
