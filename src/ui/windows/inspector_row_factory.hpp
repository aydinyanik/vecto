#pragma once

#include "vecto/core/editor_services.hpp"
#include "../numeric_field_factory.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

// Builds inspector rows from the property presentation table
// (core::find_property_definition) and the descriptor summaries of
// EditorCore::common_properties. Rows bind to the inspector's refresh; numbers
// and colors stream through its edit gesture, booleans and choices commit
// through set_properties. Tabs keep their custom controls and layout.
class InspectorRowFactory final {
 public:
  struct Names final {
    QString number_row;      // NumericField object name prefix
    QString number_field;    // its editor's object name prefix; empty leaves it unnamed
    QString check, choice;   // checkbox and combo object name prefixes
    QString label;           // form label object name prefix; empty leaves it unnamed
    std::string stream;      // numeric edit transaction
    std::string color;       // color edit transaction
    std::string edit;        // boolean and choice commands
    std::string reset;       // choice reset command
    bool center_checks{};    // vertically center checkboxes in their form row
    bool caption_names{};    // a field's accessible name is its shown caption
    bool commit_before_key{};  // key commands first commit a pending numeric edit
  };
  struct Hooks final {
    // Runs on each new field before its key and label bind, which may replace
    // its tool tip with the attribute help.
    std::function<void(QWidget* field, const core::PropertyDescriptor&)> decorate;
    // A custom key binding (address provider); nullopt binds the property itself.
    std::function<std::optional<AuthoredControlBinding>(const core::PropertyDescriptor&)> binding;
    // The presentation of properties outside the shared table (custom properties);
    // null falls back to core::find_property_definition.
    std::function<const core::PropertyDefinition*(std::string_view)> definition;
    // Boolean component rows and their resets may commit through a family command.
    std::function<core::ActionResult(std::string_view, const core::PropertyValue&)> commit;
    // Component-address families can stream their selected owners atomically.
    std::function<core::ActionResult(std::string_view, double)> stream;
  };
  // The authored default of a property, for Reset to Default.
  using Default = std::function<std::optional<core::PropertyValue>(std::string_view)>;

  InspectorRowFactory(core::EditorServices& editor, InspectorRefresh& refresh, EditGesture& gesture,
                      Names names, Default default_value, std::function<void()> changed,
                      std::function<void()> preview, std::function<void(QString)> failed,
                      Hooks hooks = {});

  // Adds the descriptor's row by type: number, color, boolean or choice.
  void add_row(QFormLayout& form, const core::PropertyDescriptor& descriptor);
  void add_text(QFormLayout& form, const core::PropertyDescriptor& descriptor);

  // `shown` follows the displayed value (refresh and Escape), for companion widgets.
  vecto::ui::NumericField* number(const core::PropertyDescriptor& descriptor, QWidget* parent,
                                  QString label = {},
                                  std::function<void(std::optional<double>)> shown = {});
  QWidget* add_boolean(QFormLayout& form, const core::PropertyDescriptor& descriptor, QString caption = {});
  // A checkbox carrying its own caption (box, then text), as quick-settings bars use;
  // same bindings, keys and reset as add_boolean.
  QWidget* check(const core::PropertyDescriptor& descriptor, QWidget* parent, QString caption = {});
  // A choice over `items` (value, label); empty items use the definition's options.
  QComboBox* choice(const core::PropertyDescriptor& descriptor, QWidget* parent,
                    std::vector<std::pair<QString, QString>> items = {},
                    std::string edit = {}, QString caption = {});
  QWidget* reference(const core::PropertyDescriptor& descriptor, QWidget* parent, QString caption = {});
  QWidget* label(QString text, QWidget* field, const core::PropertyDescriptor& descriptor);

 private:
  void finish(const core::ActionResult& result);
  QWidget* boolean(const core::PropertyDescriptor& descriptor, QWidget* parent, const QString& caption, bool inline_caption);
  bool stream(std::string_view id, double value);
  void add_color(QFormLayout& form, const core::PropertyDescriptor& descriptor);
  void bind_reset(QWidget* field, const core::PropertyDescriptor& descriptor);
  void decorate(QWidget* field, const core::PropertyDescriptor& descriptor);
  AnimationKeyButton* key(QWidget* field, QWidget* parent, const core::PropertyDescriptor& descriptor);
  static void set_tooltip(QWidget* field, const core::PropertyDefinition& definition);
  [[nodiscard]] const core::PropertyDefinition& definition_of(std::string_view id) const;

  core::EditorServices& editor_;
  InspectorRefresh& refresh_;
  EditGesture& gesture_;
  Names names_;
  Default default_;
  std::function<void()> changed_;
  std::function<void()> preview_;
  std::function<void(QString)> failed_;
  Hooks hooks_;
  AuthoredControlBindings keys_;
};

}  // namespace vecto::ui::windows
