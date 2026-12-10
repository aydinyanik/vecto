#include "vecto/core/creation_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/selection_object.hpp"
namespace vecto::core {
ActionResult CreationCommands::create_selection_object(CreationMode mode) {
  return create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional,
      false, nullptr, nullptr, nullptr, false, false, nullptr, nullptr, false, nullptr, nullptr, nullptr, true);
}
ActionResult CreationCommands::create_selection_object_from_selection() {
  const auto& doc = editor_.session.document();
  const auto roots = doc.hierarchy_roots(editor_.session.selection().ordered);
  if (roots.empty()) return {false, "Select one or more objects first"};
  SelectionObjectIntent rules;
  for (const auto& root : roots) {
    if (selection_object(doc, root)) continue;
    for (auto at = std::optional{root}; at; at = doc.parent_of(*at)) {
      const auto name = doc.name_of(*at);
      if (name.empty() || name.find_first_of("/*?;\\\n\r") != name.npos ||
          name.front() == ' ' || name.back() == ' ')
        return {false, "Rename objects with path separators, wildcards or rule separators before creating a Selection Object"};
    }
    if (!rules.include.empty()) rules.include += ';';
    rules.include += selection_object_path(doc, root);
  }
  if (rules.include.empty()) return {false, "Select objects other than Selection Objects"};
  std::string error;
  if (!valid_selection_rules(rules.include, &error)) return {false, error};
  return create_node(NodeKind::group, CreationMode::normal, ConstraintKind::hinge, nullptr, ForceKind::directional,
      false, nullptr, nullptr, nullptr, false, false, nullptr, nullptr, false, nullptr, nullptr, nullptr, true,
      nullptr, &rules);
}
}
