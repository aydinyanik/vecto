#pragma once

#include "animation_key_button.hpp"
#include "vecto/core/editor_types.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

// Shared lifetime policy for dynamic inspectors. Time/sample changes update
// existing controls; only context/schema/layout changes reconstruct them. Keep
// sampled values out of the structure key. Register layout-dependent choices
// with layout_value(), and every control with bind() or bind_sampled().
class InspectorRefresh final {
 public:
  // `retain_across_selection` keeps rows when another selection shows the same
  // properties, whatever their eligible counts, for pages whose rows capture
  // neither the selected owners nor their counts.
  bool update(const core::EditorServices& editor,
              std::vector<core::PropertyDescriptor> properties = {},
              std::vector<std::string> structure = {},
              bool retain_on_document_edits = false,
              bool retain_across_selection = false);

  const core::PropertyDescriptor* property(std::string_view id) const;
  const std::vector<core::PropertyDescriptor>& properties() const;
  std::optional<core::PropertyValue> value(std::string_view id) const;
  std::optional<core::PropertyValue> layout_value(std::string_view id);

  // Run once on construction, then only when the displayed value/mixed state
  // changes or a document snapshot is restored. Unanimated and disabled tracks
  // do not cause redundant widget writes.
  void bind(std::string_view id, std::function<void()> refresh);
  // Composite controls (profiles, references, audio meters) own their cheap
  // equality/gesture checks. They still share the same structural lifetime.
  void bind_sampled(std::function<void()> refresh);

  void reset();

  static void refresh_animation(QWidget* root);

  // Focus alone must never suppress restored values. Call on each refresh,
  // including when the displayed value has not changed since the last sample.
  static bool preserve_pending_input(QWidget* field, const core::EditorServices& editor);

 private:
  struct Context final {
    std::uint64_t session{}, revision{};
    core::Uuid artboard;
    core::SelectionState selection;
    std::vector<std::string> structure;
    friend bool operator==(const Context&, const Context&) = default;
  };
  struct Binding final { std::string id; std::function<void()> refresh; };
  static const core::PropertyDescriptor* find(const std::vector<core::PropertyDescriptor>& properties,
                                             std::string_view id);
  static bool same_value(const core::PropertyDescriptor* a, const core::PropertyDescriptor* b);
  std::optional<Context> context_;
  std::uint64_t restore_generation_{};
  std::vector<core::PropertyDescriptor> properties_;
  std::vector<std::string> layout_properties_;
  std::vector<Binding> bindings_;
};

} // namespace vecto::ui::windows
