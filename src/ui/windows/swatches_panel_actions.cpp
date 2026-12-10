#include "swatches_panel.hpp"
#include "paint_color_sets.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/swatch_commands.hpp"

#include "color_picker_animation_bindings.hpp"
#include "compact_appearance_color_control.hpp"
#include "swatch_drop.hpp"
#include "swatch_link_ui.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtGui/QDropEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include "product_dialog.hpp"
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>

#include <algorithm>
#include <limits>

namespace vecto::ui::windows {

SwatchesPanel::~SwatchesPanel() {
  cancelPreview(false);
  if (picker_) picker_->cancelEditing();
  picker_keys_.reset();
  delete picker_;
  delete new_swatch_popover_.data();
}

void SwatchesPanel::hideEvent(QHideEvent* event) { cancelPreview(); QWidget::hideEvent(event); }

bool SwatchesPanel::eventFilter(QObject* watched, QEvent* event) {
  // Matches the Brushes panel: any press, wheel, key or deactivation ends a hover preview.
  if (hovered_ && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::TabletPress ||
      event->type() == QEvent::Wheel || event->type() == QEvent::KeyPress ||
      event->type() == QEvent::ShortcutOverride || event->type() == QEvent::WindowDeactivate))
    cancelPreview();
  return QWidget::eventFilter(watched, event);
}

void SwatchesPanel::report(const core::ActionResult& result) {
  if (!result.ok) { if (callbacks_.failed) callbacks_.failed(QString::fromStdString(result.message)); }
  else if (!result.message.empty() && callbacks_.failed) callbacks_.failed(QString::fromStdString(result.message));
  if (result.ok && callbacks_.changed) callbacks_.changed();
  dirty_ = true;
  refresh();
}

void SwatchesPanel::dragEnterEvent(QDragEnterEvent* event) {
  if (event->mimeData()->hasFormat(QString::fromLatin1(kColorSetMimeType))) {
    event->setDropAction(Qt::CopyAction);
    event->accept();
    return;
  }
  if (!dragged_color(event->mimeData(), editor_.session.document())) { QWidget::dragEnterEvent(event); return; }
  event->setDropAction(Qt::CopyAction);
  event->accept();
}

void SwatchesPanel::dragMoveEvent(QDragMoveEvent* event) {
  if (!event->mimeData()->hasFormat(QString::fromLatin1(kColorSetMimeType)) &&
      !dragged_color(event->mimeData(), editor_.session.document())) { event->ignore(); return; }
  event->setDropAction(Qt::CopyAction);
  event->accept();
}

void SwatchesPanel::dropEvent(QDropEvent* event) {
  if (event->mimeData()->hasFormat(QString::fromLatin1(kColorSetMimeType))) {
    std::vector<core::Color> colors;
    for (const auto& line : event->mimeData()->data(QString::fromLatin1(kColorSetMimeType)).split('\n'))
      if (const auto color = core::parse_color_hex(line.trimmed().toStdString())) colors.push_back(*color);
    if (colors.empty()) { event->ignore(); return; }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    // Deferred like a single color: the new swatches rebuild the grids delivering this drop.
    QMetaObject::invokeMethod(this, [this, colors] { report(addColorSetGroup(colors)); }, Qt::QueuedConnection);
    return;
  }
  const auto color = dragged_color(event->mimeData(), editor_.session.document());
  if (!color) { event->ignore(); return; }
  event->setDropAction(Qt::CopyAction);
  event->accept();
  const auto value = *color;
  // Deferred: the new swatch rebuilds the grids that are delivering this drop.
  QMetaObject::invokeMethod(this, [this, value] {
    report(editor_.swatches.create_swatch(core::color_hex(value), value, core::SwatchType::global));
  }, Qt::QueuedConnection);
}

// A Color Set dropped from the Paint Brush bar: one swatch group, one undo step.
core::ActionResult SwatchesPanel::addColorSetGroup(const std::vector<core::Color>& colors) {
  // Swatches need no selection: without one, the selection-free artboard transaction
  // still snapshots the document, so the whole set is one undo step.
  const bool selected = !editor_.session.selection().ordered.empty();
  const auto begun = selected ? editor_.session.begin_transaction("Add Color Set")
                              : editor_.session.begin_artboard_transaction("Add Color Set");
  if (!begun.ok) return begun;
  core::Uuid group;
  auto result = editor_.swatches.create_swatch_group("Color Set", &group);
  for (const auto& color : colors) {
    if (!result.ok) break;
    result = editor_.swatches.create_swatch(core::color_hex(color), color, core::SwatchType::global, group);
  }
  if (!result.ok) { (void)editor_.session.cancel_transaction(); return result; }
  return editor_.session.commit_transaction();
}

QString SwatchesPanel::askName(const QString& title, const QString& initial) {
  return prompt_text(this, title, QStringLiteral("Name"), initial).value_or(QString{}).trimmed();
}

std::vector<core::AnimationPropertyAddress> SwatchesPanel::targetAddresses(bool other_target) const {
  std::vector<core::AnimationPropertyAddress> addresses;
  if (!callbacks_.targets) return addresses;
  const bool stroke = (callbacks_.stroke_active && callbacks_.stroke_active()) != other_target;
  for (const auto& entry : callbacks_.targets(stroke))
    addresses.push_back({entry.target.id, core::appearance_color_animation_property(entry.entry)});
  return addresses;
}

core::ActionResult SwatchesPanel::applySwatch(const core::Uuid& swatch, bool other_target,
                                              core::SwatchApplyMode mode) {
  const auto targets = targetAddresses(other_target);
  if (targets.empty()) return {false, "Select objects with a Fill or Stroke to apply a swatch"};
  const auto* intent = editor_.session.document().swatches.find_swatch(swatch);
  if (!intent || intent->kind != core::SwatchKind::color) return editor_.swatches.apply_swatch(swatch, targets, mode);
  const bool own = !editor_.session.transaction_active();
  if (own) if (const auto begun = editor_.session.begin_transaction("Apply Swatch"); !begun.ok) return begun;
  auto result = switchTargetsToSolid(other_target);
  if (result.ok) result = editor_.swatches.apply_swatch(swatch, targets, mode);
  if (!own) return result;
  if (!result.ok) { (void)editor_.session.cancel_transaction(); return result; }
  auto commit = editor_.session.commit_transaction();
  if (commit.ok && commit.message.empty()) commit.message = result.message;
  return commit;
}

// A solid color replaces a gradient's look: gradient-mode targets switch to
// Solid (their gradient stays authored intent) in the caller's undo record.
core::ActionResult SwatchesPanel::switchTargetsToSolid(bool other_target) {
  if (!callbacks_.targets) return {true, {}};
  const bool stroke = (callbacks_.stroke_active && callbacks_.stroke_active()) != other_target;
  // Fills leave their gradient material type; Strokes disable their along-path
  // gradient (kept, just not enabled).
  std::vector<core::AppearanceEntrySelection> fills, strokes;
  for (const auto& selection : callbacks_.targets(stroke))
    if (const auto* entries = editor_.session.document().appearance.appearance_entries(selection.target)) {
      const auto entry = std::ranges::find(*entries, selection.entry, &core::AppearanceEntry::id);
      if (entry == entries->end()) continue;
      if (entry->kind == core::AppearanceEntryKind::fill && entry->material.type != core::FillMaterialType::solid &&
          entry->material.type != core::FillMaterialType::unknown)
        fills.push_back(selection);
      else if (entry->kind == core::AppearanceEntryKind::stroke && entry->path_length_material &&
               entry->path_length_material->enabled)
        strokes.push_back(selection);
    }
  core::ActionResult result{true, {}};
  if (!fills.empty()) result = editor_.appearance.set_fill_material_type(fills, core::FillMaterialType::solid);
  if (result.ok && !strokes.empty()) result = editor_.appearance.set_path_length_material(strokes, false);
  return result;
}

core::ActionResult SwatchesPanel::applyColor(core::Color color, bool other_target) {
  if (!callbacks_.targets) return {false, "No color targets"};
  const bool stroke = (callbacks_.stroke_active && callbacks_.stroke_active()) != other_target;
  const auto selections = callbacks_.targets(stroke);
  if (selections.empty()) return {false, "Select objects with a Fill or Stroke to apply a color"};
  // A copied color replaces links: make the linked targets unique first, in
  // the same undo record, so the edit never retargets their swatch.
  const bool own = !editor_.session.transaction_active();
  if (own) if (const auto begun = editor_.session.begin_transaction("Apply Color"); !begun.ok) return begun;
  std::vector<core::AnimationPropertyAddress> linked;
  for (const auto& address : targetAddresses(other_target))
    if (core::swatch_link(editor_.session.document(), address)) linked.push_back(address);
  core::ActionResult result{true, {}};
  if (!linked.empty()) result = editor_.swatches.make_swatch_links_unique(linked);
  if (result.ok) result = switchTargetsToSolid(other_target);
  core::AppearanceProperties properties; properties.color = color;
  if (result.ok) result = editor_.appearance.set_appearance_properties(selections, properties, "Apply Color");
  if (!own) return result;
  if (!result.ok) { (void)editor_.session.cancel_transaction(); return result; }
  return editor_.session.commit_transaction();
}

core::ActionResult SwatchesPanel::applyChip(const SwatchChip& chip, bool other_target) {
  return chip.source == SwatchChip::Source::swatch ? applySwatch(chip.id, other_target)
                                                   : applyColor(chip.color, other_target);
}

bool SwatchesPanel::inkActive() const { return callbacks_.ink_active && callbacks_.ink_active(); }

// Painting: Shift+click adds the color to the Paint Brush's Color Set or removes it
// (docs/features/color-sets.md). Library colors stay unlinked, like a plain click.
bool SwatchesPanel::toggleColorSet(const SwatchChip& chip, Qt::KeyboardModifiers modifiers, bool linkable) {
  if (!modifiers.testFlag(Qt::ShiftModifier) || !callbacks_.color_sets_active || !callbacks_.color_sets_active())
    return false;
  if (chip.stops.size() >= 2) {
    report({false, "A gradient swatch cannot be used as brush color"});
    return true;
  }
  const bool link = linkable && chip.source == SwatchChip::Source::swatch && chip.type != core::SwatchType::plain;
  const auto message = toggle_paint_color_set(chip.color, link ? chip.id : core::Uuid{});
  if (!message.isEmpty()) {
    report({false, message.toStdString()});
    return true;
  }
  if (chip.source != SwatchChip::Source::recent) {
    editor_.swatches.note_recent_color(chip.color);
    dirty_ = true;
  }
  rebuild();
  return true;
}

core::ActionResult SwatchesPanel::useAsInk(const SwatchChip& chip, bool linkable) {
  if (chip.stops.size() >= 2) return {false, "A gradient swatch cannot be used as brush color"};
  if (!callbacks_.set_ink) return {true, {}};
  // Same rule as the Paint bar's ink picker: Global/Spot stay linked, Plain copies.
  const bool link = linkable && chip.source == SwatchChip::Source::swatch && chip.type != core::SwatchType::plain;
  callbacks_.set_ink(chip.color, link ? chip.id : core::Uuid{});
  // A Recent chip is already recent; moving it would shift the grid under the pointer.
  if (chip.source != SwatchChip::Source::recent) {
    editor_.swatches.note_recent_color(chip.color);
    dirty_ = true;
  }
  return {true, {}};
}

void SwatchesPanel::cancelPreview(bool notify) {
  if (!hovered_) return;
  hovered_.reset();
  (void)editor_.session.cancel_transaction();
  if (notify && callbacks_.preview) callbacks_.preview();
}

void SwatchesPanel::previewChip(const SwatchChip* chip, bool from_flyout) {
  std::optional<std::pair<int, std::string>> key;
  if (chip) key = std::pair{static_cast<int>(chip->source),
                            chip->source == SwatchChip::Source::swatch ? chip->id.text() : core::color_hex(chip->color)};
  if (key == hovered_) return;
  cancelPreview();
  if (!chip || inkActive() || editor_.session.transaction_active() || (!from_flyout && !isVisible()) ||
      targetAddresses(false).empty())
    return;
  const auto copy = *chip;
  if (!editor_.session.begin_transaction("Preview Swatch").ok) return;
  hovered_ = key;
  if (!applyChip(copy, false).ok) { cancelPreview(); return; }
  if (callbacks_.preview) callbacks_.preview();
}

void SwatchesPanel::chipClicked(const Section& section, int index, Qt::KeyboardModifiers modifiers) {
  if (index < 0 || index >= static_cast<int>(section.chips.size())) return;
  const auto chip = section.chips[static_cast<std::size_t>(index)];
  cancelPreview(false);
  marked_.reset();
  if (toggleColorSet(chip, modifiers, true)) return;
  if (chip.source == SwatchChip::Source::swatch) {
    if (modifiers.testFlag(Qt::ControlModifier) || modifiers.testFlag(Qt::MetaModifier)) {
      // Panel multi-selection for editing; no application.
      select_resource_chip(selected_,chip.id,modifiers);
      dirty_ = true; rebuild();
      return;
    }
    select_resource_chip(selected_,chip.id,modifiers);
    dirty_ = true;
  }
  // While painting, a click picks the brush color and leaves the selection alone.
  if (inkActive()) { report(useAsInk(chip, true)); rebuild(); return; }
  if (targetAddresses(false).empty()) { (void)useAsInk(chip, true); rebuild(); return; }
  const auto result = applyChip(chip, modifiers.testFlag(Qt::AltModifier));
  // The applied color is also the current brush color, like one shared color well.
  if (result.ok) (void)useAsInk(chip, true);
  report(result);
}

void SwatchesPanel::appendColorActions(QMenu& menu, const SwatchChip& chip, bool library_chip) {
  menu.setToolTipsVisible(true);
  // A gradient is compared and shown by its first stop.
  const auto color = chip.stops.empty() ? chip.color : chip.stops.front().color;
  auto* similar = menu.addAction(QStringLiteral("Find Similar"), this, [this, color] {
    search_->setText(QStringLiteral("similar to ") + QString::fromStdString(core::color_hex(color)));
  });
  similar->setObjectName(QStringLiteral("SwatchFindSimilar"));
  similar->setToolTip(attribute_tooltip(QStringLiteral("SwatchFindSimilar")));
  auto* open = menu.addAction(QStringLiteral("Open in Color Panel"), this, [this, color, name = chip.name] {
    if (callbacks_.open_in_color_panel) callbacks_.open_in_color_panel(color, name);
  });
  open->setObjectName(QStringLiteral("SwatchOpenInColorPanel"));
  open->setToolTip(attribute_tooltip(QStringLiteral("SwatchOpenInColorPanel")));
  open->setEnabled(static_cast<bool>(callbacks_.open_in_color_panel));
  // A document, Recent or Document Colors chip can point at where it came from.
  if (const auto origin = library_chip ? std::nullopt : libraryOrigin(chip)) {
    auto* show = menu.addAction(origin->preset ? QStringLiteral("Show Preset") : QStringLiteral("Show Library"), this,
                                [this, origin = *origin] { showLibraryOrigin(origin); });
    show->setObjectName(QStringLiteral("SwatchShowPreset"));
    show->setToolTip(attribute_tooltip(QStringLiteral("SwatchShowPreset")));
  }
  menu.addSeparator();
}

void SwatchesPanel::chipContext(const Section& section, int index, QPoint global, QWidget* anchor) {
  if (index < 0 || index >= static_cast<int>(section.chips.size())) return;
  cancelPreview();
  const auto chip = section.chips[static_cast<std::size_t>(index)];
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("SwatchContextMenu"));
  appendColorActions(menu, chip, false);
  if (chip.source != SwatchChip::Source::swatch) {
    const auto hex = QString::fromStdString(core::color_hex(chip.color));
    menu.addAction(QStringLiteral("Add to Swatches"), this, [this, chip, hex] {
      report(editor_.swatches.create_swatch(hex.toStdString(), chip.color, core::SwatchType::global));
    })->setObjectName(QStringLiteral("SwatchAddToSwatches"));
    if (chip.source == SwatchChip::Source::document)
      menu.addAction(QStringLiteral("Convert to Global"), this, [this, chip, hex] {
        report(editor_.swatches.convert_color_to_global_swatch(chip.color, hex.toStdString()));
      })->setObjectName(QStringLiteral("SwatchConvertToGlobal"));
    menu.exec(global);
    return;
  }
  const auto id = chip.id;
  menu.addAction(QStringLiteral("Edit"), this, [this, id, anchor] {
    editSwatches(std::ranges::find(selected_, id) != selected_.end() ? selected_ : std::vector{id}, anchor);
  })->setObjectName(QStringLiteral("SwatchEdit"));
  menu.addAction(QStringLiteral("Rename…"), this, [this, id, name = chip.name] {
    if (const auto next = askName(QStringLiteral("Rename Swatch"), name); !next.isEmpty())
      report(editor_.swatches.rename_swatch(id, next.toStdString()));
  })->setObjectName(QStringLiteral("SwatchRename"));
  menu.addAction(QStringLiteral("Duplicate"), this, [this, id] { report(editor_.swatches.duplicate_swatch(id)); })
      ->setObjectName(QStringLiteral("SwatchDuplicate"));
  auto* convert = menu.addMenu(QStringLiteral("Convert to"));
  for (const auto& [label, type] : {std::pair{"Global", core::SwatchType::global},
                                    std::pair{"Plain", core::SwatchType::plain},
                                    std::pair{"Spot", core::SwatchType::spot}}) {
    auto* action = convert->addAction(QString::fromLatin1(label), this, [this, id, type] {
      report(editor_.swatches.set_swatch_type(id, type));
    });
    action->setObjectName(QStringLiteral("SwatchConvert") + QString::fromLatin1(label));
    action->setCheckable(true); action->setChecked(chip.type == type); action->setEnabled(chip.type != type);
  }
  if (!editor_.session.document().swatches.swatches().groups.empty()) {
    auto* move = menu.addMenu(QStringLiteral("Move to Group"));
    move->addAction(QStringLiteral("Ungrouped"), this, [this, id] {
      report(editor_.swatches.move_swatch(id, {}, std::numeric_limits<std::size_t>::max()));
    });
    for (const auto& group : editor_.session.document().swatches.swatches().groups)
      move->addAction(QString::fromStdString(group.name), this, [this, id, group = group.id] {
        report(editor_.swatches.move_swatch(id, group, std::numeric_limits<std::size_t>::max()));
      });
  }
  const auto users = core::swatch_using_objects(editor_.session.document(), id);
  auto* select = menu.addAction(QStringLiteral("Select All Using (%1)").arg(chip.uses), this, [this, users] {
    report(editor_.session.set_selection(users));
  });
  select->setObjectName(QStringLiteral("SwatchSelectUsing"));
  select->setEnabled(!users.empty());
  // SWATCH-003: copy for another document, and library actions.
  const auto targets = std::ranges::find(selected_, id) != selected_.end() ? selected_ : std::vector{id};
  menu.addAction(QStringLiteral("Copy"), this, [this, targets] { copySwatches(targets); })
      ->setObjectName(QStringLiteral("SwatchCopy"));
  menu.addSeparator();
  appendLibraryActions(menu, targets);
  menu.addSeparator();
  menu.addAction(QStringLiteral("Delete"), this, [this, id] {
    deleteSwatches(std::ranges::find(selected_, id) != selected_.end() ? selected_ : std::vector{id});
  })->setObjectName(QStringLiteral("SwatchDelete"));
  menu.exec(global);
}

void SwatchesPanel::groupContext(const core::Uuid& group, QPoint global) {
  const auto* found = editor_.session.document().swatches.find_swatch_group(group);
  if (!found) return;
  QMenu menu(this);
  menu.addAction(QStringLiteral("Rename Group…"), this, [this, group, name = QString::fromStdString(found->name)] {
    if (const auto next = askName(QStringLiteral("Rename Group"), name); !next.isEmpty())
      report(editor_.swatches.rename_swatch_group(group, next.toStdString()));
  });
  menu.addAction(QStringLiteral("Delete Group"), this, [this, group] {
    report(editor_.swatches.delete_swatch_group(group, false));
  });
  menu.addAction(QStringLiteral("Delete Group and Swatches"), this, [this, group] {
    report(editor_.swatches.delete_swatch_group(group, true));
  });
  // SWATCH-003: Update from Library / Save to Library per group.
  std::vector<core::Uuid> members;
  for (const auto& swatch : editor_.session.document().swatches.swatches().swatches)
    if (swatch.group == group) members.push_back(swatch.id);
  menu.addSeparator();
  appendLibraryActions(menu, members);
  menu.exec(global);
}

void SwatchesPanel::deleteSwatches(std::vector<core::Uuid> swatches) {
  std::size_t uses{};
  for (const auto& id : swatches) uses += core::swatch_use_count(editor_.session.document(), id);
  if (uses) {
    if (!confirm_action(this, QStringLiteral("Delete Swatch"),
        QStringLiteral("%1 in use by %2 color fields. Each linked field keeps its current value as a local color.")
            .arg(swatches.size() == 1 ? QStringLiteral("This swatch is") : QStringLiteral("These swatches are"))
            .arg(uses),
        QStringLiteral("Delete"), ProductDialog::ButtonRole::destructive, QStringLiteral("SwatchDeleteConfirmation")))
      return;
  }
  std::erase_if(selected_, [&](const core::Uuid& id) { return std::ranges::find(swatches, id) != swatches.end(); });
  report(editor_.swatches.delete_swatches(swatches));
}

void SwatchesPanel::chipDropped(const Section& section, const core::Uuid& swatch, int index, bool replace) {
  if (!editor_.session.document().swatches.find_swatch(swatch)) return;
  if (replace) {
    if (index < 0 || index >= static_cast<int>(section.chips.size())) return;
    const auto target = section.chips[static_cast<std::size_t>(index)].id;
    const auto result = editor_.swatches.replace_swatch(swatch, target);
    report(result);
    if (!result.ok) return;
    const auto* from = editor_.session.document().swatches.find_swatch(swatch);
    const auto* to = editor_.session.document().swatches.find_swatch(target);
    if (!from || !to) return;
    ProductDialog offer(this, QStringLiteral("Replace Swatch"),
        QStringLiteral("Every use of '%1' now links to '%2'. Delete '%1'?")
            .arg(swatch_display_name(*from), swatch_display_name(*to)),
        DialogTone::question, u"trash-2");
    offer.setObjectName(QStringLiteral("SwatchReplaceDeleteOffer"));
    auto* remove = offer.add_button(QStringLiteral("Delete"), QDialog::Accepted, ProductDialog::ButtonRole::destructive);
    offer.set_default_button(offer.add_cancel_button(QStringLiteral("Keep")));
    offer.exec();
    if (offer.clicked_button() == remove) deleteSwatches({swatch});
    return;
  }
  // Manual order only: sorted and filtered views do not show the stored order.
  if (options_.sort != core::SwatchSort::manual || !search_->text().trimmed().isEmpty()) {
    if (callbacks_.failed) callbacks_.failed(QStringLiteral("Reorder swatches in Manual sort without a filter"));
    return;
  }
  // The Swatches grid shows every group side by side: a drop joins the group of the
  // chip it lands before (or after, at the end), at that place within the group.
  const int count = static_cast<int>(section.chips.size());
  const int anchor = std::min(index, count - 1);
  const auto group = anchor >= 0 && static_cast<std::size_t>(anchor) < section.chip_groups.size()
      ? section.chip_groups[static_cast<std::size_t>(anchor)] : section.group;
  std::size_t position = 0;
  for (int i = 0; i < std::min(index, count); ++i) {
    const auto at = static_cast<std::size_t>(i);
    const auto chip_group = at < section.chip_groups.size() ? section.chip_groups[at] : section.group;
    if (chip_group == group && section.chips[at].id != swatch) ++position;
  }
  report(editor_.swatches.move_swatch(swatch, group, position));
}

void SwatchesPanel::addSelectedColors() {
  const bool stroke = callbacks_.stroke_active && callbacks_.stroke_active();
  std::vector<core::Color> colors;
  for (const auto& address : targetAddresses(false))
    if (const auto color = displayed_color_value(editor_, address);
        color && std::ranges::find(colors, *color) == colors.end()) colors.push_back(*color);
  if (colors.empty()) { report({false, "Select objects with a Fill or Stroke color"}); return; }
  if (!editor_.session.begin_transaction("Add Selected Colors").ok) return;
  core::Uuid group;
  core::ActionResult result{true, {}};
  if (colors.size() > 1) result = editor_.swatches.create_swatch_group(stroke ? "Selected Strokes" : "Selected Fills", &group);
  for (const auto& color : colors) {
    if (!result.ok) break;
    result = editor_.swatches.create_swatch(core::color_hex(color), color, core::SwatchType::global, group);
  }
  if (!result.ok) { (void)editor_.session.cancel_transaction(); report(result); return; }
  report(editor_.session.commit_transaction());
}

void SwatchesPanel::newGroup() {
  const auto name = askName(QStringLiteral("New Group"), QStringLiteral("Group"));
  if (!name.isEmpty()) report(editor_.swatches.create_swatch_group(name.toStdString()));
}

void SwatchesPanel::newSwatch() {
  if (new_swatch_popover_) { new_swatch_popover_->raise(); new_swatch_popover_->activateWindow(); return; }
  auto* popover = new QFrame(this, Qt::Tool | Qt::FramelessWindowHint);
  popover->setObjectName(QStringLiteral("NewSwatchPopover"));
  popover->setAttribute(Qt::WA_DeleteOnClose);
  popover->setStyleSheet(QStringLiteral("#NewSwatchPopover{background:#22251F;border:1px solid #3A3A3A;border-radius:7px;}"));
  new_swatch_popover_ = popover;
  auto* form = new QFormLayout(popover);
  form->setContentsMargins(12, 12, 12, 12); form->setSpacing(6);
  auto* name = new QLineEdit(QStringLiteral("Swatch"), popover);
  name->setObjectName(QStringLiteral("NewSwatchName"));
  form->addRow(QStringLiteral("Name"), name);
  auto* type = new QComboBox(popover);
  type->setObjectName(QStringLiteral("NewSwatchType"));
  type->addItem(QStringLiteral("Global"), static_cast<int>(core::SwatchType::global));
  type->addItem(QStringLiteral("Plain"), static_cast<int>(core::SwatchType::plain));
  type->addItem(QStringLiteral("Spot"), static_cast<int>(core::SwatchType::spot));
  form->addRow(QStringLiteral("Type"), type);
  const auto primary = targetAddresses(false);
  const auto initial = primary.empty() ? std::optional<core::Color>{}
                                       : displayed_color_value(editor_, primary.front());
  const auto start = initial.value_or(editor_.session.document().swatches.swatches().recent.empty()
      ? core::Color{76, 141, 255, 255} : editor_.session.document().swatches.swatches().recent.front());
  auto staged = std::make_shared<core::Color>(start);
  auto before = std::make_shared<core::Color>(start);
  // The control reuses the shared picker; staged values stay local until Create.
  auto alive = std::make_shared<QPointer<CompactAppearanceColorControl>>();
  AppearanceColorSampler::Callbacks callbacks;
  callbacks.begin_sampling = [staged, before] { *before = *staged; return true; };
  callbacks.preview = [staged, alive](core::Color color) { *staged = color; if (*alive) (*alive)->setColor(color); };
  callbacks.cancel = [staged, before, alive] { *staged = *before; if (*alive) (*alive)->setColor(*before); };
  auto* value = new CompactAppearanceColorControl(QStringLiteral("NewSwatch"), false, callbacks, popover, start);
  *alive = value;
  value->setObjectName(QStringLiteral("NewSwatchColor"));
  form->addRow(QStringLiteral("Color"), value);
  auto* buttons = new QHBoxLayout;
  auto* cancel = new QPushButton(QStringLiteral("Cancel"), popover);
  auto* create = new QPushButton(QStringLiteral("Create"), popover);
  create->setObjectName(QStringLiteral("NewSwatchCreate"));
  create->setDefault(true);
  buttons->addStretch(); buttons->addWidget(cancel); buttons->addWidget(create);
  form->addRow(buttons);
  connect(cancel, &QPushButton::clicked, popover, &QWidget::close);
  connect(create, &QPushButton::clicked, this, [this, popover, name, type, staged] {
    const auto label = name->text().trimmed();
    report(editor_.swatches.create_swatch(label.isEmpty() ? "Swatch" : label.toStdString(), *staged,
                                 static_cast<core::SwatchType>(type->currentData().toInt())));
    popover->close();
  });
  popover->adjustSize();
  popover->move(menu_button_->mapToGlobal(QPoint(menu_button_->width() - popover->width(), menu_button_->height() + 4)));
  popover->show(); popover->raise(); popover->activateWindow();
  name->setFocus(); name->selectAll();
}

void SwatchesPanel::editSwatches(std::vector<core::Uuid> swatches, QWidget* anchor) {
  std::erase_if(swatches, [this](const core::Uuid& id) { return !editor_.session.document().swatches.find_swatch(id); });
  if (swatches.empty()) return;
  // Gradient swatches open the gradient swatch editor; colors use the picker.
  if (const auto gradient = std::ranges::find_if(swatches, [this](const core::Uuid& id) {
        return editor_.session.document().swatches.find_swatch(id)->kind == core::SwatchKind::gradient;
      }); gradient != swatches.end()) {
    editGradientSwatch(*gradient, anchor);
    return;
  }
  cancelPreview();
  editing_ = std::move(swatches);
  const auto addresses = [this] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& id : editing_) result.push_back(swatch_color_address(id));
    return result;
  };
  const auto changed = [this] { if (callbacks_.preview) callbacks_.preview(); dirty_ = true; refresh(); };
  const ColorPickerPopover::Callbacks callbacks{
      [this] { return editor_.swatches.begin_swatch_edit(editing_).ok; },
      [this, changed](core::Color color) {
        const auto result = editor_.swatches.edit_swatch_color(editing_, color);
        if (!result.ok) { if (callbacks_.failed) callbacks_.failed(QString::fromStdString(result.message)); return; }
        if (picker_keys_) picker_keys_->refresh();
        changed();
      },
      [this] {
        exposure_.clear();
        if (editor_.session.transaction_active()) report(editor_.session.commit_transaction());
      },
      [this, changed] {
        exposure_.clear();
        if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
        changed();
        if (callbacks_.changed) callbacks_.changed();
      },
      [this, addresses] { exposure_.begin(editor_, addresses()); },
      [this, changed](double stops) {
        const auto result = exposure_.preview(editor_, stops);
        if (!result.ok) { if (callbacks_.failed) callbacks_.failed(QString::fromStdString(result.message)); return false; }
        if (picker_keys_) picker_keys_->refresh();
        changed();
        return true;
      }};
  if (!picker_) {
    picker_ = new ColorPickerPopover(callbacks, nullptr);
    picker_->setObjectName(QStringLiteral("SwatchColorPicker"));
    picker_keys_ = std::make_unique<ColorPickerAnimationBindings>(editor_, *picker_, QStringLiteral("Swatch Color"),
        addresses, [this, changed] { changed(); if (callbacks_.changed) callbacks_.changed(); },
        [this](QString error) { if (callbacks_.failed) callbacks_.failed(std::move(error)); });
  }
  const auto& document = editor_.session.document();
  const auto first = core::sampled_swatch_color(document, editing_.front(), editor_.timeline.current_frame());
  bool mixed{};
  for (const auto& id : editing_)
    mixed = mixed || core::sampled_swatch_color(document, id, editor_.timeline.current_frame()) != first;
  picker_->setMixedColor(mixed);
  if (const auto* swatch = document.swatches.find_swatch(editing_.front())) picker_->setDefaultValue(swatch->color);
  picker_->showBelow(anchor ? *anchor : *static_cast<QWidget*>(this), first.value_or(core::Color{}), callbacks,
                     QStringLiteral("Swatch"));
}

}  // namespace vecto::ui::windows
