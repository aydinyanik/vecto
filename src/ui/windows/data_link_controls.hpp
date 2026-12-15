#pragma once
// The Link section of a data link's Node FX card (docs/features/data-sources.md 8.4): the
// Source, Column and Key Column, the keyable Data Table rows (Row by, Row Index, Key,
// Interpolate, If Empty), Remap for Number targets and Disconnect. Edits apply to every link in
// `links()` (the matching links of a multi-selection) in one undo step.
#include "vecto/core/editor_services.hpp"
#include "vecto/core/property_link.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <vector>

class QCheckBox;
class QLabel;
class QVBoxLayout;

namespace vecto::ui::windows {
class DataCellFields;
class NodeGraphGroupControls;

class DataLinkControls final : public QWidget {
 public:
  DataLinkControls(core::EditorServices& editor, std::function<std::vector<core::NodeGraphRef>()> links,
                   std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();

 private:
  void apply(const core::ActionResult& result);
  // Each link's Data Table input `field` that has a base value (a keyable socket).
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::string_view field) const;

  core::EditorServices& editor_;
  std::function<std::vector<core::NodeGraphRef>()> links_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QLabel* summary_{};
  DataCellFields* cell_{};
  QVBoxLayout* sockets_layout_{};
  NodeGraphGroupControls* sockets_{};
  QCheckBox* remap_{};
  bool refreshing_{};
};

}  // namespace vecto::ui::windows
