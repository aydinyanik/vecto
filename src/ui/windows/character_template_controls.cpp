#include "character_template_controls.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "character_edit_state.hpp"
#include "product_dialog.hpp"
#include "rig_synonym_settings.hpp"
#include "settings_window.hpp"
#include "ui_icons.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>

namespace vecto::ui::windows {
namespace {

std::function<void(const core::Uuid&)>& exporter() {
  static std::function<void(const core::Uuid&)> stored;
  return stored;
}

QString text_of(std::string_view text) { return QString::fromUtf8(text.data(), qsizetype(text.size())); }

// Menu items carry their help as a wrapped tooltip (a plain menu tooltip is one long line).
void help(QAction* action, const QString& id) {
  action->setObjectName(id);
  action->setToolTip(QStringLiteral("<qt>%1</qt>").arg(attribute_tooltip(id).toHtmlEscaped()));
}

QMenu* template_menu(QMenu& parent, const QString& title, const QString& id,
                     const std::vector<core::CharacterTemplate>& templates) {
  auto* menu = parent.addMenu(title);
  menu->setToolTipsVisible(true);
  help(menu->menuAction(), id);
  menu->setEnabled(!templates.empty());
  // Each template item carries its submenu's help; without one the menu shows the bare name.
  for (const auto& pattern : templates) {
    auto* item = menu->addAction(text_of(pattern.name));
    item->setData(text_of(pattern.id.text()));
    item->setToolTip(menu->menuAction()->toolTip());
  }
  return menu;
}

core::Uuid chosen_id(const QAction* action) { return core::Uuid{action->data().toString().toStdString()}; }

void open_menu(core::EditorServices& editor, QToolButton* anchor, const CharacterMoreActions& actions) {
  const auto owner = actions.owner();
  const auto& document = editor.session.document();
  const auto* definition = document.characters.find(owner);
  if (!definition) return;
  const auto templates = document.character_templates.all();
  QMenu menu(anchor);
  menu.setToolTipsVisible(true);
  auto* start = template_menu(menu, QStringLiteral("Start from Template"), QStringLiteral("character.template.start"),
                              templates);
  auto* save = menu.addAction(QStringLiteral("Save as Template…"));
  help(save, QStringLiteral("character.template.save"));
  // Off while a suggestion waits for Accept or Discard: it would save the chains from before it.
  save->setEnabled(!definition->chains.empty() && !pending_character_suggestions().contains(owner));
  menu.addSeparator();
  auto* exported = template_menu(menu, QStringLiteral("Export Template to Asset Library"),
                                 QStringLiteral("character.template.export"), templates);
  exported->setEnabled(!templates.empty() && static_cast<bool>(exporter()));
  auto* rename = template_menu(menu, QStringLiteral("Rename Template"), QStringLiteral("character.template.rename"),
                               templates);
  auto* remove = template_menu(menu, QStringLiteral("Delete Template"), QStringLiteral("character.template.delete"),
                               templates);
  menu.addSeparator();
  auto* synonyms = menu.addAction(QStringLiteral("Edit Name Synonyms…"));
  help(synonyms, QStringLiteral("character.synonyms"));

  const auto* chosen = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
  if (!chosen) return;
  if (chosen == synonyms) {
    open_rigging_settings(anchor->window());
    return;
  }
  auto& rig = editor.drawing_layers;
  if (chosen == save) {
    const auto base = document.character_templates.unique_name(document.name_of(owner));
    const auto name = prompt_text(anchor, QStringLiteral("Save as Template"), QStringLiteral("Template name"),
                                  text_of(base), QStringLiteral("Save"));
    if (name) actions.report(rig.save_character_template(owner, name->trimmed().toStdString(), installed_rig_synonyms()));
    return;
  }
  const auto id = chosen_id(chosen);
  const auto* pattern = document.character_templates.find(id);
  if (!pattern) return;
  if (chosen->parent() == start) {
    suggest_character_from_template(editor, owner, *pattern);
    actions.suggested();
  } else if (chosen->parent() == exported) {
    exporter()(id);
  } else if (chosen->parent() == rename) {
    const auto name = prompt_text(anchor, QStringLiteral("Rename Template"), QStringLiteral("Template name"),
                                  text_of(pattern->name), QStringLiteral("Rename"));
    if (name) actions.report(rig.rename_character_template(id, name->trimmed().toStdString()));
  } else if (chosen->parent() == remove) {
    actions.report(rig.remove_character_template(id));
  }
}

}  // namespace

void suggest_character_from_template(core::EditorServices& editor, const core::Uuid& owner,
                                     const core::CharacterTemplate& pattern) {
  pending_character_suggestions()[owner] =
      core::character_template_suggestion(editor.session.document(), owner, pattern, installed_rig_synonyms());
  set_character_picking(false);
  character_edit_changed();
}

void set_character_template_exporter(std::function<void(const core::Uuid&)> exporter_function) {
  exporter() = std::move(exporter_function);
}

QToolButton* create_character_more_button(core::EditorServices& editor, QWidget* parent, CharacterMoreActions actions) {
  auto* more = new QToolButton(parent);
  more->setObjectName(QStringLiteral("character.more"));
  set_icon_button(more, u"ellipsis", QString(), {16, 16});
  more->setFixedSize(24, 24);
  more->setAutoRaise(true);
  more->setAccessibleName(QStringLiteral("Character templates"));
  bind_attribute_help(more, QStringLiteral("character.more"));
  QObject::connect(more, &QToolButton::clicked, more, [&editor, more, actions = std::move(actions)] {
    open_menu(editor, more, actions);
  });
  return more;
}

}  // namespace vecto::ui::windows
