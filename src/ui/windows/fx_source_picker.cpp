#include "fx_source_picker.hpp"
#include "attribute_help.hpp"
#include "menu_button.hpp"
#include "../field_menu_command.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtWidgets/QMenu>
#include <memory>

namespace vecto::ui::windows {
ObjectReferencePicker* make_fx_source_picker(core::EditorServices& editor, QWidget* parent, QString name,
    QString label, EffectSourceMember member, std::function<void(const core::EffectProperties&)> changed, bool branches,
    std::function<void(const core::EffectProperties&)> preview) {
  auto pending = std::make_shared<std::optional<core::FxBranchSource>>();
  const auto choose = [&editor, pending](core::FxBranchSource source) {
    for (const auto& existing : editor.session.displayed_document().fx_branch_sources())
      if (existing.owner == source.owner && existing.definition == source.definition && existing.group == source.group) {
        *pending = existing; return existing.id;
      }
    if (*pending && (*pending)->owner == source.owner && (*pending)->definition == source.definition &&
        (*pending)->group == source.group) return (*pending)->id;
    source.id = core::make_uuid_v7(); *pending = source; return source.id;
  };
  auto* field = new ObjectReferencePicker({
      [pending, member, changed](std::optional<core::Uuid> value) {
        core::EffectProperties patch; (patch.*member).emplace(value);
        if (value && *pending && (*pending)->id == *value) patch.branch_source = **pending;
        changed(patch);
      },
      [&editor, pending](const core::Uuid& id) {
        const auto& document = editor.session.displayed_document();
        const auto* source = document.find_fx_branch_source(id);
        if (!source && *pending && (*pending)->id == id) source = &**pending;
        return QString::fromStdString(source ? core::fx_branch_source_name(document, *source) : std::string(document.name_of(id)));
      }, {},
      [&editor, choose, branches, member](const QMimeData* mime) -> std::optional<core::Uuid> {
        if (branches) if (const auto drag = owner_tag_from_mime(mime); drag && drag->kind == "effect") {
          const auto& document = editor.session.displayed_document();
          if (drag->document != document.id()) return {};
          for (const auto& definition : document.appearance.style_definitions()) {
            core::FxBranchSource source{{}, drag->owner, definition.id, drag->id};
            if (core::valid_fx_branch_source(document, source)) return choose(source);
          }
          return {};
        }
        return member == &core::EffectProperties::fx_reference_source ? std::nullopt : object_reference_from_mime(mime);
      }, [&editor, choose, branches, member](const QModelIndex& row) -> std::optional<core::Uuid> {
        if (!row.isValid()) return {};
        const auto kind = row.data(Qt::UserRole + 1).toString();
        const core::Uuid id{row.data(Qt::UserRole).toString().toStdString()};
        if (kind == "appearance-effect" && branches) {
          const core::Uuid definition{row.data(Qt::UserRole + 2).toString().toStdString()};
          const auto& document = editor.session.document();
          for (auto parent = row.parent(); parent.isValid(); parent = parent.parent()) {
            const core::Uuid owner{parent.data(Qt::UserRole).toString().toStdString()};
            core::FxBranchSource source{{}, owner, definition, id};
            if (core::valid_fx_branch_source(document, source)) return choose(source);
          }
          return {};
        }
        if (member == &core::EffectProperties::fx_reference_source || kind == "artboard" || kind.endsWith("-tag") || kind.startsWith("appearance-")) return {};
        return id.empty() ? std::nullopt : std::optional{id};
      }}, parent);
  if (preview) field->setPreview([pending, member, preview](std::optional<core::Uuid> value) {
    core::EffectProperties patch; (patch.*member).emplace(value);
    if (value && *pending && (*pending)->id == *value) patch.branch_source = **pending;
    preview(patch);
  });
  field->setObjectName(std::move(name));
  field->setLabels(std::move(label), "None", branches ? "Pick artwork or drop an FX filter/group; use FX to choose an output" : "Pick an object from the canvas or Object Manager", "Clear source reference");
  if (!branches) return field;
  auto* button = new MenuButton(field); button->setText("FX"); button->setObjectName("FxBranchSourcePicker");
  button->setAccessibleName("Choose FX branch output");
  bind_attribute_help(button, "FxBranchSourcePicker");
  field->layout()->addWidget(button);
  QObject::connect(button, &QToolButton::clicked, field, [&editor, field, button, choose] {
    auto* menu = new QMenu(field); menu->setAttribute(Qt::WA_DeleteOnClose);
    const auto& document = editor.session.displayed_document();
    for (const auto& definition : document.appearance.style_definitions())
      for (const auto& owner : document.appearance.style_owners(definition.id))
        for (const auto& effect : definition.effects) {
          core::FxBranchSource source{{},owner,definition.id,effect.id};
          if (!core::valid_fx_branch_source(document,source)) continue;
          auto* action = menu->addAction(QString::fromStdString(core::fx_branch_source_name(document,source)));
          QObject::connect(action, &QAction::triggered, field, [field,choose,source] {
            ui::run_field_menu_command(field, field, [field,choose,source] { field->editValue(choose(source)); });
          });
        }
    if (menu->isEmpty()) menu->addAction("No FX outputs available")->setEnabled(false);
    menu->popup(button->mapToGlobal(QPoint(0,button->height())));
  });
  return field;
}
} // namespace vecto::ui::windows
