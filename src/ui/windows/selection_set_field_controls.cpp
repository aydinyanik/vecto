#include "selection_set_field_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/field_commands.hpp"

namespace vecto::ui::windows {

void add_text_effector_selection_controls(QFormLayout& form, core::EditorServices& editor,
    std::function<void()> committed, std::function<void(QString)> failed,
    InspectorRefresh* refresh) {
  std::vector<core::Uuid> targets;
  std::vector<core::SelectionSetRef> assigned;
  for (const auto& id : editor.session.inspected_selection().ordered)
    if (const auto* e = editor.session.document().find_effector(id); e && e->kind == core::EffectorKind::text) {
      targets.push_back(id);
      for (const auto& ref : e->text_selections)
        if (std::ranges::find(assigned, ref) == assigned.end()) assigned.push_back(ref);
    }
  auto* list = new QWidget(form.parentWidget());
  const std::string property = "effector.text.selections";
  list->setObjectName(QString::fromStdString(property));
  list->setAccessibleName(QStringLiteral("Assigned Selection Sets"));
  auto* layout = new QVBoxLayout(list);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  const auto apply = [&editor, targets, committed, failed](std::optional<core::SelectionSetRef> next,
                                                         std::optional<core::SelectionSetRef> previous = {}) {
    const auto result = editor.text.edit_text_effector_selections(targets, std::move(next), std::move(previous));
    if (!result.ok) failed(QString::fromStdString(result.message)); else committed();
  };
  const auto available = [&editor](std::optional<core::SelectionSetRef> ref) {
    if (ref && !ref->key.starts_with("characters/")) return std::optional<core::SelectionSetRef>{};
    return ref && !selection_set_name(editor.session.displayed_document(), *ref, true).isEmpty() ? ref : std::nullopt;
  };
  const auto add = [&](std::optional<core::SelectionSetRef> ref) {
    bool mixed = false;
    if (ref)
      mixed = std::ranges::any_of(targets, [&](const auto& id) {
        const auto& sets = editor.session.document().find_effector(id)->text_selections;
        return std::ranges::find(sets, *ref) == sets.end();
      });
    auto* picker = new SelectionSetReferencePicker({
        .changed = [apply, ref](auto next) { if (next || ref) apply(next, ref); },
        .display_name = [&editor, mixed](const auto& value) {
          auto name = selection_set_name(editor.session.displayed_document(), value);
          const auto owner = QString::fromStdString(std::string(editor.session.document().name_of(value.owner)));
          if (name.isEmpty()) return QStringLiteral("Missing: ") + QString::fromStdString(value.key);
          name = owner + QStringLiteral(" / ") + name;
          if (selection_set_name(editor.session.displayed_document(), value, true).isEmpty()) name += QStringLiteral(" · Disabled");
          if (mixed) name += QStringLiteral(" · Mixed");
          return name;
        },
        .from_mime = [available](const auto* mime) { return available(selection_set_from_mime(mime)); },
        .from_tree = [available](const QModelIndex& row) { return available(selection_set_from_index(row)); }}, list);
    picker->setObjectName(ref ? QStringLiteral("SelectionSetReference") : QStringLiteral("SelectionSetAdd"));
    picker->setLabels(QStringLiteral("Selection Set"), QStringLiteral("Drop or pick a selection set"),
        QStringLiteral("Pick a Selection Set row in the Object Manager"), QStringLiteral("Remove this Selection Set reference"));
    picker->setReference(ref);
    if (refresh) refresh->bind_sampled([picker, ref] { picker->setReference(ref); });
    picker->setProperty("vectoMixed", mixed);
    bind_authored_key(editor, {.animatable = false, .property = property},
                      committed, failed, picker, list);
    layout->addWidget(picker);
  };
  for (const auto& ref : assigned) add(ref);
  add(std::nullopt);
  bind_property_reset(list, [apply] { apply(std::nullopt); });
  bind_authored_key(editor, {.animatable = false, .property = property},
                   committed, failed, list, form.parentWidget());
  form.addRow(QStringLiteral("Selection Sets"), list);
}

}  // namespace vecto::ui::windows
