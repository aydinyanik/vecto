#include "character_selection_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/text_commands.hpp"

namespace vecto::ui::windows {

bool can_create_character_selection(const core::EditorServices& editor) {
  const auto& edit = editor.session.text_edit();
  return edit && edit->selection_start() < edit->selection_end() && edit->composition.empty() &&
      !editor.session.transaction_active() && editor.session.document().find_text(edit->owner) &&
      std::ranges::find(editor.session.inspected_selection().ordered, edit->owner) != editor.session.inspected_selection().ordered.end() &&
      !editor.session.document().effective_lock(edit->owner, core::LockScope::full_branch);
}

QAction* add_character_selection_creation(QMenu& menu, core::EditorServices& editor,
    std::function<void()> committed, std::function<void(QString)> failed) {
  auto* action = menu.addAction(QStringLiteral("Create Character Selection Set…"));
  action->setObjectName(QStringLiteral("CreateCharacterSelectionSetAction"));
  action->setToolTip(QStringLiteral("Save the selected characters of the Text object being edited as a named selection set."));
  action->setEnabled(can_create_character_selection(editor));
  QObject::connect(&menu, &QMenu::aboutToShow, action, [&editor, action] {
    action->setEnabled(can_create_character_selection(editor));
  });
  QObject::connect(action, &QAction::triggered, &menu, [&editor, committed, failed, parent = menu.parentWidget()] {
    if (!can_create_character_selection(editor)) return;
    const auto owner = editor.session.text_edit()->owner;
    const auto name = prompt_text(parent, QStringLiteral("Character Selection Set"), QStringLiteral("Name"),
        QStringLiteral("Character Selection"), QStringLiteral("Create")).value_or(QString{});
    if (name.isEmpty()) return;
    const auto result = editor.text.edit_character_selection(owner, {}, name.toStdString(), "create");
    if (!result.ok) failed(QString::fromStdString(result.message)); else committed();
  });
  return action;
}

void append_character_selection_context_menu(QMenu& menu, core::EditorServices& editor,
    std::function<void()> committed, std::function<void(QString)> failed) {
  if (!can_create_character_selection(editor)) return;
  menu.addSeparator();
  add_character_selection_creation(menu, editor, std::move(committed), std::move(failed));
}

QWidget* make_character_selection_control(core::EditorServices& editor,
    std::function<void()> committed, std::function<void(QString)> failed, QWidget* parent) {
  auto* button = new QToolButton(parent);
  button->setText(QStringLiteral("Selections"));
  button->setObjectName(QStringLiteral("CharacterSelectionSets"));
  button->setAccessibleName(QStringLiteral("Character Selection Sets"));
  button->setToolTip(QStringLiteral("Save selected source characters as reusable named sets. Drag their Object Manager rows into a Text Effector's Selections list."));
  QObject::connect(button, &QToolButton::clicked, button, [&editor, committed, failed, button] {
    const auto owner = editor.session.text_edit() ? std::optional{editor.session.text_edit()->owner} : editor.session.inspected_selection().primary;
    const auto* text = owner ? editor.session.document().find_text(*owner) : nullptr;
    if (!text) return;
    QMenu menu(button);
    const auto command = [&](QMenu* container, QString label, std::string id, std::string action, std::string name = {}) {
      auto* item = container->addAction(label);
      QObject::connect(item, &QAction::triggered, button, [&editor, committed, failed, button, owner = *owner, id, action, name] {
        auto title = name;
        if (action == "rename") {
          const auto entered = prompt_text(button, QStringLiteral("Character Selection Set"), QStringLiteral("Name"),
              QString::fromStdString(name.empty() ? "Character Selection" : name), QStringLiteral("Rename")).value_or(QString{});
          if (entered.isEmpty()) return;
          title = entered.toStdString();
        }
        const auto result = editor.text.edit_character_selection(owner, id, title, action);
        if (!result.ok) failed(QString::fromStdString(result.message)); else committed();
      });
      return item;
    };
    const bool range = editor.session.text_edit() && editor.session.text_edit()->selection_start() < editor.session.text_edit()->selection_end();
    add_character_selection_creation(menu, editor, committed, failed);
    menu.addSeparator();
    for (const auto& set : text->character_selections) {
      auto* submenu = menu.addMenu(QString::fromStdString(set.name));
      command(submenu, QStringLiteral("Add Selected Characters"), set.id, "add")->setEnabled(range);
      command(submenu, QStringLiteral("Remove Selected Characters"), set.id, "subtract")->setEnabled(range);
      command(submenu, QStringLiteral("Expand to Whole Words"), set.id, "words");
      command(submenu, QStringLiteral("Expand to Whole Lines"), set.id, "lines");
      command(submenu, QStringLiteral("Rename…"), set.id, "rename", set.name);
      command(submenu, QStringLiteral("Delete Set"), set.id, "delete");
    }
    menu.exec(button->mapToGlobal(QPoint(0, button->height())));
  });
  return button;
}

}  // namespace vecto::ui::windows
