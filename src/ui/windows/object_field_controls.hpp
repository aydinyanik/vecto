#pragma once
#include "inspector_refresh.hpp"

#include <QtCore/QString>
#include <QtWidgets/QFormLayout>

#include "vecto/core/effector_field_intent.hpp"

#include <functional>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;
struct EditorServices;
}

namespace vecto::ui::windows {

// Object Field "Objects": one shared object picker per referenced object across the
// selected Object Fields (mixed entries are marked), a trailing row that adds one, and
// Select Objects. The list is structural, so it is not animatable; Reset clears it.
void add_object_field_sources(QFormLayout& form, core::EditorServices& editor,
    std::function<void()> committed, std::function<void(QString)> failed, InspectorRefresh* refresh = nullptr);

// The same list for any Field object list: which Field kind and member it edits, its
// property prefix (core::object_field_source_property protocol), and its labels.
struct FieldObjectListSpec final {
  core::FieldKind kind;
  std::vector<core::Uuid> core::FieldIntent::* list;
  std::string_view prefix;
  std::string_view object_name;  // picker object name; "Add" / "SelectObjects" suffixes follow it
  std::string_view label;
  std::string_view accessible;
  std::string_view noun;  // undo label noun, e.g. "Curvature Source"
  std::string_view select_tooltip;
};
extern const FieldObjectListSpec kCurvatureFieldSources;
extern const FieldObjectListSpec kCurvatureFieldOccluders;
extern const FieldObjectListSpec kGrowthFieldSources;
extern const FieldObjectListSpec kGrowthFieldSeeds;
extern const FieldObjectListSpec kGrowthFieldBridges;
void add_field_object_list(QFormLayout& form, core::EditorServices& editor, const FieldObjectListSpec& spec,
    std::function<void()> committed, std::function<void(QString)> failed, InspectorRefresh* refresh = nullptr);

// The same list control for any object list the inspected objects hold, edited through the
// core::object_field_source_property protocol under `prefix`.
struct ObjectListSpec final {
  std::string_view prefix;
  QString list_name;    // object name of the list
  QString entry_name;   // of each entry's picker
  QString add_name;     // of the trailing picker that adds an object
  QString select_name;  // of Select Objects; also its catalog help ID when `help` is set
  std::string_view label;
  std::string_view accessible;
  std::string_view noun;  // undo label noun, e.g. "Avoid Object"
  std::string_view select_tooltip;  // used without `help`
  QString help;  // catalog help ID of the pickers; empty keeps the picker's own hints
  // The list `target` holds, or nullptr when it has no list of this kind.
  std::function<const std::vector<core::Uuid>*(const core::Document&, const core::Uuid& target)> list;
};
void add_object_list(QFormLayout& form, core::EditorServices& editor, const ObjectListSpec& spec,
    std::function<void()> committed, std::function<void(QString)> failed, InspectorRefresh* refresh = nullptr);

}  // namespace vecto::ui::windows
