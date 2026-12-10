#include "inspector_refresh.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPlainTextEdit>
#include <QtGui/QTextDocument>

namespace vecto::ui::windows {

bool InspectorRefresh::preserve_pending_input(QWidget* field, const core::EditorServices& editor) {
  const auto generation = static_cast<qulonglong>(editor.session.document_restore_generation());
  const auto session = static_cast<qulonglong>(editor.session.document_session_generation());
  const auto previous = field->property("inspectorInputRestore");
  const bool restored = previous.isValid() && (previous.toULongLong() != generation ||
      field->property("inspectorInputSession").toULongLong() != session);
  field->setProperty("inspectorInputRestore", generation);
  field->setProperty("inspectorInputSession", session);
  if (restored) return false;
  auto* line = qobject_cast<QLineEdit*>(field);
  if (qobject_cast<QAbstractSpinBox*>(field)) line = field->findChild<QLineEdit*>();
  if (line) return line->hasFocus() && line->isModified();
  if (auto* text = qobject_cast<QPlainTextEdit*>(field))
    return text->hasFocus() && text->document()->isModified();
  return false;
}

bool InspectorRefresh::update(const core::EditorServices& editor,
            std::vector<core::PropertyDescriptor> properties,
            std::vector<std::string> structure,
            bool retain_on_document_edits,
            bool retain_across_selection) {
  const auto restore_generation = editor.session.document_restore_generation();
  const bool restored = restore_generation_ != restore_generation;
  restore_generation_ = restore_generation;
  // Fully rebound composite controls can treat authored value edits as
  // nonstructural while retaining session, selection and schema boundaries.
  Context next{editor.session.document_session_generation(),
      retain_on_document_edits ? 0 : editor.session.document().mutation_revision(),
      editor.session.active_artboard_id(),
      retain_across_selection ? core::SelectionState{} : editor.session.inspected_selection(), std::move(structure)};
  bool retain = context_ && *context_ == next &&
      std::ranges::equal(properties_, properties, [retain_across_selection](const auto& a, const auto& b) {
        return a.id == b.id && a.type == b.type && a.label == b.label &&
            a.animatable == b.animatable && (retain_across_selection || a.eligible == b.eligible);
      });
  for (const auto& id : layout_properties_)
    retain = retain && same_value(find(properties_, id), find(properties, id));
  auto previous = std::move(properties_);
  properties_ = std::move(properties);
  context_ = std::move(next);
  if (!retain) {
    bindings_.clear(); layout_properties_.clear();
    return false;
  }
  // History can finish a live edit and restore the last bound value before an
  // inspector refresh. The widget still holds its preview in that case.
  for (const auto& binding : bindings_)
    if (restored || binding.id.empty() || !same_value(find(previous, binding.id), property(binding.id)))
      binding.refresh();
  return true;
}

const core::PropertyDescriptor* InspectorRefresh::property(std::string_view id) const { return find(properties_, id); }

const std::vector<core::PropertyDescriptor>& InspectorRefresh::properties() const { return properties_; }

std::optional<core::PropertyValue> InspectorRefresh::value(std::string_view id) const {
  const auto* descriptor = property(id);
  return descriptor && !descriptor->mixed ? descriptor->common_value : std::nullopt;
}

std::optional<core::PropertyValue> InspectorRefresh::layout_value(std::string_view id) {
  if (std::ranges::find(layout_properties_, id) == layout_properties_.end())
    layout_properties_.emplace_back(id);
  return value(id);
}

void InspectorRefresh::bind(std::string_view id, std::function<void()> refresh) {
  refresh(); bindings_.push_back({std::string(id), std::move(refresh)});
}

void InspectorRefresh::bind_sampled(std::function<void()> refresh) { bind({}, std::move(refresh)); }

void InspectorRefresh::reset() {
  restore_generation_ = 0;
  context_.reset(); properties_.clear(); layout_properties_.clear(); bindings_.clear();
}

void InspectorRefresh::refresh_animation(QWidget* root) {
  if (!root) return;
  for (auto* child : root->findChildren<QWidget*>(QStringLiteral("animationFieldBinding")))
    if (auto* binding = dynamic_cast<AnimationKeyButton*>(child)) binding->refresh();
}

const core::PropertyDescriptor* InspectorRefresh::find(const std::vector<core::PropertyDescriptor>& properties,
                                           std::string_view id) {
  const auto found = std::ranges::find(properties, id, &core::PropertyDescriptor::id);
  return found == properties.end() ? nullptr : &*found;
}

bool InspectorRefresh::same_value(const core::PropertyDescriptor* a, const core::PropertyDescriptor* b) {
  return a && b ? a->mixed == b->mixed && a->common_value == b->common_value : a == b;
}

}  // namespace vecto::ui::windows
