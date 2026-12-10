#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "compact_appearance_color_control.hpp"
#include "object_reference_picker.hpp"
#include "vecto/core/node_graph_primitives.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLineEdit>

class QHBoxLayout;
class QLabel;
namespace vecto::ui::windows {
QHBoxLayout* node_graph_row_layout(QWidget& owner);
void add_node_graph_row_field(QHBoxLayout& layout, QWidget& field, QLabel* caption);
bool node_graph_field_reference(core::PropertyGraphNodeKind kind, std::string_view id);
QStringList native_choice_labels(const core::NativeGraphProperty& property);
QString native_input_label(const core::PropertyGraphNode& node, std::size_t port);
std::string native_property_label(const core::PropertyGraphNode& node, const core::NativeGraphProperty& spec);
// The inspector's help for a native setting, for its row and its socket.
QString native_field_tooltip(const core::NativeGraphProperty& spec);
// The shared single-row editor. Retained forms and painted-card engagement use
// this same binding/gesture implementation; its parent owns the widget lifetime.
class NodeGraphNativeRow final : public QWidget {
 public:
  using Addresses = std::function<std::vector<core::AnimationPropertyAddress>(std::string_view)>;
  NodeGraphNativeRow(core::EditorServices& editor, const core::PropertyGraphNode& node,
      core::NativeGraphProperty spec, std::string_view type_label, Addresses addresses,
      std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent,
      std::function<void(int)> schema_changed = {});
  void refresh();
  void refreshLabel(const core::PropertyGraphNode& node);
  void finish(bool cancel = false);
  bool editing() const;
  QWidget* field() const { return field_; }
  ui::ScrubbableDoubleSpinBox* number() const { return number_; }
  const core::NativeGraphProperty& spec() const { return spec_; }
  std::function<void(NodeGraphNativeRow*)> starting;
  // Replaces the generic graph-value edit, e.g. Noise rows that must use the noise binding path.
  std::function<core::ActionResult(const core::AnimationValue&)> apply;
  // A text structure row edits the graph with the text, never a keyed value.
  std::function<void(const std::string&)> structure_text;
 protected:
  bool eventFilter(QObject* object, QEvent* event) override;
 private:
  void showStructure(const core::PropertyGraphNode& node);
  bool begin(QWidget* field);
  void change(const core::AnimationValue& value);
  core::EditorServices& editor_;
  core::NativeGraphProperty spec_;
  Addresses addresses_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::function<void(int)> schema_changed_;
  QWidget* field_{};
  ui::ScrubbableDoubleSpinBox* number_{};
  MixedStateCheckBox* boolean_{};
  QComboBox* combo_{};
  QLineEdit* text_{};
  CompactAppearanceColorControl* color_{};
  ObjectReferencePicker* reference_{};
  AnimationKeyButton* key_{};
  QPointer<QWidget> active_;
  bool refreshing_{};
  // The document history state the number field last showed; see refresh().
  std::uint64_t restore_generation_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_(); refresh();
      }, [this] { active_.clear(); }};
};
}
