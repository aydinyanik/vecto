#include "hierarchy_audio_fx.hpp"
#include "hierarchy_tree.hpp"
#include "hierarchy_tree_style.hpp"
#include "product_dialog.hpp"
#include "../field_menu_command.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QTimer>
#include <QtGui/QDropEvent>
#include <QtWidgets/QMenu>
#include <QtWidgets/QApplication>

namespace vecto::ui::windows {
namespace {
class AudioFxClipboard final : public QObject {
 public:
  explicit AudioFxClipboard(QObject* parent) : QObject(parent) { setObjectName("AudioFxClipboard"); }
  std::vector<core::AudioEffectCopy> effects;
};
AudioFxClipboard& clipboard() {
  for (auto* child : qApp->children())
    if (child->objectName() == "AudioFxClipboard") return *static_cast<AudioFxClipboard*>(child);
  return *new AudioFxClipboard(qApp);
}
core::Uuid row_id(const QModelIndex& row, int role = Qt::UserRole) {
  return core::Uuid{row.data(role).toString().toStdString()};
}
core::AudioFxSelection row_ref(const QModelIndex& row) {
  return {row_id(row, Qt::UserRole + 2),
      row.data(Qt::UserRole + 1).toString() == "audio-fx-effect" ? row_id(row) : core::Uuid{},
      row_id(row, Qt::UserRole + 3)};
}
}
core::AnimationPropertyAddress audio_fx_property(const core::Document& document, const core::AudioFxSelection& ref,
                                                std::string_view member) {
  const auto* tag = core::audio_fx_tag(document, ref);
  if (!tag) return {};
  return ref.effect.empty() ? core::AnimationPropertyAddress{ref.owner, core::audio_chain_address(tag->id)}
      : core::AnimationPropertyAddress{tag->definition, core::audio_effect_address(ref.effect, member)};
}
QString audio_effect_name(core::AudioEffectKind kind) {
  const auto label = core::kAudioEffectKindLabels[std::size_t(kind)];
  return QString::fromUtf8(label.data(), qsizetype(label.size()));
}
const core::AudioEffect* find_audio_effect(const core::Document& document, const core::Uuid& effect) {
  const auto definition = core::audio_effect_definition(document, effect);
  const auto* style = definition ? document.appearance.find_style_definition(*definition) : nullptr;
  if (!style || !style->audio_fx) return nullptr;
  const auto found = std::ranges::find(style->audio_fx->effects, effect, &core::AudioEffect::id);
  return found == style->audio_fx->effects.end() ? nullptr : &*found;
}
void configure_audio_category(QMenu& menu, QWidget* origin, core::EditorServices& editor,
                              std::function<void()> changed, std::function<void(QString)> error) {
  for (auto* action : menu.actions()) if (auto* audio = action->menu(); audio && audio->title() == "Audio") {
    populate_audio_effect_menu(*audio, origin, editor, std::move(changed), std::move(error));
    const auto refresh = [audio, &editor] {
      const bool enabled = !editor.images.audio_fx_owners().empty() && !editor.session.transaction_active();
      audio->setEnabled(enabled);
      for (auto* effect : audio->actions()) effect->setEnabled(enabled);
    };
    refresh();
    QObject::connect(&menu, &QMenu::aboutToShow, audio, refresh);
    return;
  }
}
void audio_fx_row_values(HierarchyRowValues& values, const core::EditorServices& editor, const HierarchyRowKey& key) {
  const auto& document = editor.session.displayed_document();
  const auto* tag = core::audio_fx_tag(document, {key.owner, {}, key.style});
  if (!tag) return;
  const auto* definition = core::audio_fx_definition(document, tag->id);
  const auto& chain = *definition->audio_fx;
  const bool add = key.kind == HierarchyRowKind::audio_fx_add_effect;
  const bool effect = key.kind == HierarchyRowKind::audio_fx_effect;
  QString name = add ? QStringLiteral("+ Effect") : QString::fromStdString(definition->name);
  bool enabled = tag->enabled;
  if (effect) {
    const auto found = std::ranges::find(chain.effects, key.id, &core::AudioEffect::id);
    if (found == chain.effects.end()) return;
    name = audio_effect_name(found->kind);
    enabled = found->enabled;
  }
  values.shared = true;
  values.flags = Qt::ItemIsEnabled | Qt::ItemIsDropEnabled;
  if (!add) values.flags |= Qt::ItemIsSelectable;
  if (!add) values.flags |= Qt::ItemIsDragEnabled;
  if (!add && !effect) values.flags |= Qt::ItemIsEditable;
  values.set(Qt::DisplayRole, name);
  values.set(kHierarchyNameRole, name);
  values.set(Qt::UserRole, QString::fromStdString(key.id.text()));
  values.set(Qt::UserRole + 1, add ? "audio-fx-add-effect" : effect ? "audio-fx-effect" : "audio-fx-tag");
  values.set(Qt::UserRole + 2, QString::fromStdString(key.owner.text()));
  values.set(Qt::UserRole + 3, QString::fromStdString(tag->id.text()));
  values.set(kHierarchyEnabledRole, enabled);
  values.set(Qt::AccessibleTextRole, name + (add ? QString{} : enabled ? " · enabled" : " · bypassed"));
  values.set(Qt::ToolTipRole, effect ? name + " audio effect · drag to reorder · right-click for stack commands" :
      add ? "Add an audio effect" : "Audio FX · ordered audio processing stack");
}

void add_audio_fx_action(QMenu& menu, QWidget* origin, core::EditorServices& editor, const QString& action_name,
                         std::function<void()> changed, std::function<void(QString)> error) {
  auto* action = menu.addAction(QStringLiteral("Add FX Chain"));
  action->setObjectName(action_name);
  const auto refresh = [action, &editor] {
    const auto owners = editor.images.audio_fx_owners();
    action->setEnabled(!editor.session.transaction_active() && !owners.empty());
  };
  refresh();
  QObject::connect(&menu, &QMenu::aboutToShow, action, refresh);
  QObject::connect(action, &QAction::triggered, origin, [origin, &editor, changed, error] {
    ui::run_field_menu_command(origin, origin, [&editor, changed, error] {
      auto result = editor.images.add_audio_fx();
      if (!result.ok) error(QString::fromStdString(result.message));
      else changed();
    });
  });
}

void populate_audio_effect_menu(QMenu& menu, QWidget* origin, core::EditorServices& editor,
                               std::function<void()> changed, std::function<void(QString)> error,
                               std::function<std::vector<core::AudioFxSelection>()> targets) {
  menu.setToolTipsVisible(true);
  for (std::size_t index = 0; index < core::kAudioEffectKindLabels.size(); ++index) {
    const auto kind = static_cast<core::AudioEffectKind>(index);
    auto* entry = menu.addAction(audio_effect_name(kind).replace('&', QStringLiteral("&&")));  // literal '&', no mnemonic
    entry->setObjectName(QStringLiteral("AddAudio%1Action").arg(audio_effect_name(kind)));
    entry->setToolTip("Requires an unlocked clip with an audio stream");
    const auto refresh = [entry, &editor, targets] {
      const auto& document = editor.session.document();
      const bool available = targets ? std::ranges::any_of(targets(), [&](const auto& ref) {
        return core::audio_fx_tag(document, ref) &&
            !document.effective_lock(ref.owner, core::LockScope::full_branch) &&
            !document.effective_lock(ref.owner, core::LockScope::hierarchy);
      }) : !editor.images.audio_fx_owners().empty();
      entry->setEnabled(!editor.session.transaction_active() && available);
    };
    refresh();
    QObject::connect(&menu, &QMenu::aboutToShow, entry, refresh);
    QObject::connect(entry, &QAction::triggered, origin, [origin, &editor, changed, error, targets, kind] {
      ui::run_field_menu_command(origin, origin, [&editor, changed, error, targets, kind] {
        auto result = targets ? editor.images.select_audio_fx(targets()) : core::ActionResult{true, {}};
        if (result.ok) result = editor.images.add_audio_effect(kind);
        if (!result.ok) error(QString::fromStdString(result.message)); else changed();
      });
    });
  }
}

void show_audio_fx_menu(QWidget* parent, QPoint global, core::EditorServices& editor,
                       std::vector<core::AudioFxSelection> refs, bool add_only,
                       std::function<void()> changed, std::function<void(QString)> error) {
  if (refs.empty()) return;
  QMenu menu(parent);
  const auto action = [&](const QString& label, auto command) {
    QObject::connect(menu.addAction(label), &QAction::triggered, parent,
        [parent, command, changed, error] {
      ui::run_field_menu_command(parent, parent, [command, changed, error] {
        const auto result = command();
        if (!result.ok) error(QString::fromStdString(result.message));
        else changed();
      });
    });
  };
  if (add_only) {
    // Adding targets chains, independently of a selected effect's lifetime.
    for (auto& ref : refs) ref.effect = {};
    populate_audio_effect_menu(menu, parent, editor, changed, error, [refs] { return refs; });
  } else if (std::ranges::all_of(refs, [](const auto& ref) { return !ref.effect.empty(); })) {
    action("Copy", [&editor, refs] { clipboard().effects = editor.images.copy_audio_effects(refs); return core::ActionResult{true, {}}; });
    auto* paste = menu.addAction("Paste");
    paste->setEnabled(!clipboard().effects.empty());
    QObject::connect(paste, &QAction::triggered, parent, [parent, &editor, refs, changed, error] {
      ui::run_field_menu_command(parent, parent, [&editor, refs, changed, error] {
        auto result = editor.images.select_audio_fx(refs);
        if (result.ok) result = editor.images.paste_audio_effects(clipboard().effects, {}, refs.front().effect);
        if (!result.ok) error(QString::fromStdString(result.message)); else changed();
      });
    });
    action("Move Up", [&editor, refs] { return editor.images.move_audio_effects(refs, -1); });
    action("Move Down", [&editor, refs] { return editor.images.move_audio_effects(refs, 1); });
    action("Duplicate", [&editor, refs] { return editor.images.duplicate_audio_effects(refs); });
    menu.addSeparator();
    action("Delete", [&editor, refs] { return editor.images.remove_audio_effects(refs); });
  } else {
    action("Make Unique", [&editor, refs] { return editor.images.make_audio_fx_unique(refs); });
    action("Rename", [parent, &editor, refs] {
      const auto* definition = core::audio_fx_definition(editor.session.document(), refs.front().chain);
      const auto name = prompt_text(parent, "Rename FX Chain", "Name", QString::fromStdString(definition->name));
      return name ? editor.images.rename_audio_fx(refs.front(), name->toStdString()) : core::ActionResult{true, {}};
    });
    action("Remove FX Chain", [&editor, refs] { return editor.images.remove_audio_chains(refs); });
  }
  menu.exec(global);
}

bool HierarchyTree::activateAudioFx(const QModelIndex& row) {
  const auto kind = row.data(Qt::UserRole + 1).toString();
  if (!kind.startsWith("audio-fx-")) return false;
  if (kind == "audio-fx-add-effect") {
    auto refs = editor_.images.selected_audio_fx();
    if (refs.empty() || std::ranges::none_of(refs, [&](const auto& ref) { return ref.owner == row_ref(row).owner && ref.chain == row_ref(row).chain; }))
      refs = {row_ref(row)};
    // Anchored under the painted + Effect button, like the visual FX add row.
    const QPoint anchor(hierarchy_control_x(kHierarchyNameLeft, row.data(kHierarchyDepthRole).toInt()) - hierarchy_px(6),
                        visualRect(row).bottom());
    show_audio_fx_menu(this, viewport()->mapToGlobal(anchor), editor_, refs, true, changed_, failed_);
    return true;
  }
  std::vector<core::AudioFxSelection> refs;
  for (const auto& selected : selectionModel()->selectedRows())
    if (selected.data(Qt::UserRole + 1).toString() == kind) refs.push_back(row_ref(selected));
  if (refs.empty()) refs.push_back(row_ref(row));
  focusTag({}, HierarchyTagFocus::none);
  const auto result = editor_.images.select_audio_fx(std::move(refs));
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
  return true;
}

bool HierarchyTree::activateAudioFxBadge(const QModelIndex& row, QPoint point) {
  const auto tag = styleTagAt(row, point);
  if (!tag || !core::audio_fx_definition(editor_.session.document(), *tag)) return false;
  consumed_tag_press_ = true;
  rename_candidate_id_.clear();
  tag_press_position_ = point;
  pending_tag_id_ = QString::fromStdString(tag->text());
  pending_tag_kind_ = HierarchyTagFocus::fx;
  const auto owner = row_id(row);
  setExpanded(row, !isExpanded(row));
  focusTag({}, HierarchyTagFocus::none);
  const auto result = editor_.images.select_audio_fx({{owner, {}, *tag}});
  if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  return true;
}

bool HierarchyTree::showAudioFxContextMenu(QPoint point) {
  const auto row = indexAt(point);
  if (const auto tag = styleTagAt(row, point); tag && core::audio_fx_definition(editor_.session.document(), *tag)) {
    show_audio_fx_menu(this, viewport()->mapToGlobal(point), editor_, {{row_id(row), {}, *tag}}, false, changed_, failed_);
    return true;
  }
  const auto kind = row.data(Qt::UserRole + 1).toString();
  if (!kind.startsWith("audio-fx-")) return false;
  auto refs = editor_.images.selected_audio_fx();
  if (std::ranges::find(refs, row_ref(row)) == refs.end()) refs = {row_ref(row)};
  show_audio_fx_menu(this, viewport()->mapToGlobal(point), editor_, refs, kind == "audio-fx-add-effect", changed_, failed_);
  return true;
}

void HierarchyTree::selectAudioFxRows(QItemSelection& selection, QModelIndex& current) const {
  for (const auto& ref : editor_.images.selected_audio_fx()) {
    const auto owner = model_->rowIndex(ref.owner);
    bool found = false;
    const auto visit = [&](auto&& self, const QModelIndex& parent) -> void {
      for (int i = 0; i < model_->rowCount(parent); ++i) {
        const auto row = model_->index(i, 0, parent);
        const auto kind = row.data(Qt::UserRole + 1).toString();
        if ((kind == "audio-fx-effect" && row_id(row) == ref.effect) ||
             (kind == "audio-fx-tag" && ref.effect.empty() && row_id(row) == ref.chain)) {
          selection.select(row, row); current = row; found = true;
        }
        if (kind == "audio-fx-tag") self(self, row);
      }
    };
    visit(visit, owner);
    if (!found && ref.effect.empty()) {
      selection.select(owner, owner); current = owner;
    }
  }
}

bool HierarchyTree::audioFxDrag(QDropEvent* event, bool drop) {
  if (!dragged_audio_fx_) return false;
  const auto row = indexAt(event->position().toPoint());
  const auto kind = row.data(Qt::UserRole + 1).toString();
  const bool copy = event->modifiers().testFlag(Qt::AltModifier);
  const bool chain = dragged_audio_fx_->effect.empty();
  const bool object = kind == "object";
  if ((event->source() && event->source() != this) ||
       (kind != "audio-fx-effect" && kind != "audio-fx-add-effect" && kind != "audio-fx-tag" && !(chain && object))) {
    event->ignore(); return true;
  }
  const auto target = row_ref(row);
  const auto& document = editor_.session.document();
  const bool after = !object && event->position().y() > visualRect(row).center().y();
  auto before = chain ? target.chain : kind == "audio-fx-effect" ? row_id(row) : core::Uuid{};
  if (chain && after) {
    const auto chains = core::audio_fx_chains(document, target.owner);
    const auto found = std::ranges::find(chains, before);
    before = found == chains.end() || std::next(found) == chains.end() ? core::Uuid{} : *std::next(found);
  } else if (!chain && after && !before.empty()) {
    const auto& effects = core::audio_fx_definition(document, target.chain)->audio_fx->effects;
    auto found = std::ranges::find(effects, before, &core::AudioEffect::id);
    before = ++found == effects.end() ? core::Uuid{} : found->id;
  }
  if (drop) {
    const auto result = chain ? editor_.images.transfer_audio_chain(*dragged_audio_fx_, object ? row_id(row) : target.owner,
        before, copy, copy && event->modifiers().testFlag(Qt::ControlModifier))
        : editor_.images.transfer_audio_effect(*dragged_audio_fx_, target, before, copy);
    if (!result.ok) { reject(event, QString::fromStdString(result.message)); return true; }
    event->setDropAction(copy ? Qt::CopyAction : Qt::MoveAction); acceptDrop(event);
  } else {
    drop_preview_ = DropPreview{row, {}, after ? BelowItem : AboveItem, std::nullopt, row.data(kHierarchyDepthRole).toInt()};
    viewport()->update();
    event->setDropAction(copy ? Qt::CopyAction : Qt::MoveAction); event->accept();
  }
  return true;
}
} // namespace vecto::ui::windows
