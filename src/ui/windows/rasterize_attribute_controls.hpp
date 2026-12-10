#pragma once
// The Rasterize Attribute node's settings in Attributes (docs/features/procedural-materials.md,
// section 4.1): the named attribute it draws. Its card shows the same row and the
// Interpretation. The name is structure, like a reference: one undo step, never keyed.

#include "vecto/core/appearance.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/editor_services.hpp"

#include <QtWidgets/QWidget>

#include <functional>
#include <string>
#include <vector>

class QLineEdit;

namespace vecto::ui::windows {

class RasterizeAttributeControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  RasterizeAttributeControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
                             std::function<void(QString)> failed, QWidget* parent = nullptr);
  bool gestureActive() const { return false; }
  void setEffect(const core::EffectEntry*);

 private:
  struct Target {
    core::NodeGraphRef graph;
    core::Uuid node;
    std::string name;
  };
  std::vector<Target> targets() const;
  // Names the attribute on every selected Rasterize Attribute node: one undo step.
  void set_name(const std::string& name);
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QLineEdit* name_{};
  bool active_{};
};

}  // namespace vecto::ui::windows
