#pragma once
#include <QtCore/QObject>
#include <functional>
class QTreeWidget;
namespace vecto::core { struct EditorServices; struct Uuid; }
namespace vecto::ui::windows {
class TimelineDrawingLane;
// Workspace-only views over the same timeline and selection.
class DopeSheetPresentation final : public QObject {
 public:
  DopeSheetPresentation(core::EditorServices&, TimelineDrawingLane&, QTreeWidget&, std::function<void()> changed);
  [[nodiscard]] bool properties() const { return view_ == 0; }
  [[nodiscard]] bool includes(const core::Uuid&) const;
 private:
  core::EditorServices& editor_;
  int view_{};
};
}
