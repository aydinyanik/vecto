#include "effector_assignment_controls.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "grouped_combo_box.hpp"
#include "../../evaluation/clone_space_sources.hpp"
#include "../../evaluation/particles_3d_fields.hpp"
#include "hierarchy_audio_fx.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/image_field_source.hpp"
#include "vecto/core/field_point_modes.hpp"
#include <QtWidgets/QTabWidget>

#include <array>
#include <span>

namespace vecto::ui::windows {

void AssignmentControls::apply_field_tree(FieldLayerTree* tree) {
  std::vector<std::pair<std::size_t, std::optional<std::size_t>>> order;
  const auto walk = [&](auto&& self, QTreeWidgetItem* parent, std::optional<std::size_t> parent_index) -> void {
    for (int i = 0; i < parent->childCount(); ++i) {
      auto* item = parent->child(i); const auto index = item->data(0, Qt::UserRole).toULongLong();
      order.emplace_back(index, parent_index); self(self, item, index);
    }
  }; walk(walk, tree->invisibleRootItem(), {});
  std::vector<std::pair<core::Uuid, std::vector<core::FieldAssignment>>> lists;
  for (const auto& owner : field_owners()) {
    const auto* source = core::field_layers(editor_.session.displayed_document(), owner);
    const auto* primary = assignments(*assignment_selection().primary);
    if (!source || !primary || source->size() != primary->size()) continue;
    bool matches = true;
    for (std::size_t i = 0; i < source->size(); ++i) matches &= matching_layer(*source, i);
    if (!matches) continue;
    std::vector<core::FieldAssignment> next;
    for (const auto& [index, parent] : order) {
      auto layer = (*source)[index]; layer.parent_id = parent ? std::optional{(*source)[*parent].id} : std::nullopt;
      next.push_back(std::move(layer));
    }
    lists.emplace_back(owner, std::move(next));
  }
  finish(editor_.fields.set_field_layer_lists(std::move(lists)));
  QTimer::singleShot(0, this, [this] { rebuild_fields(); });
}

bool AssignmentControls::reveal_layer(const core::Uuid& owner, const core::Uuid& layer) {
  const auto selection = assignment_selection(); const auto owners = field_owners();
  if (mode_ != Mode::fields || !selection.primary || std::ranges::find(owners, owner) == owners.end()) return false;
  // The list shows the primary owner's layers; a matching layer of another owner shares its row.
  const auto* layers = assignments(owner); const auto* primary = assignments(*selection.primary);
  if (!layers || !primary) return false;
  const auto found = std::ranges::find(*layers, layer, &core::FieldAssignment::id);
  const auto index = std::size_t(found - layers->begin());
  if (found == layers->end() || !matching_layer(*layers, index)) return false;
  selected_layer_ = (*primary)[index].id;
  for (auto parent = (*primary)[index].parent_id; parent;) {
    std::erase(collapsed_layers_, *parent);
    const auto* group = core::find_field_layer(*primary, *parent); parent = group ? group->parent_id : std::nullopt;
  }
  // After the caller shows this page, so its scroll position is final.
  QTimer::singleShot(0, this, [this] {
    rebuild_fields();
    // Once the rebuilt page has its layout.
    QTimer::singleShot(0, this, [this] {
      for (auto* tree : findChildren<QTreeWidget*>(QStringLiteral("FieldLayerList"))) {
        if (auto* item = tree->currentItem()) tree->scrollToItem(item);
        ensureWidgetVisible(tree);
      }
    });
  });
  return true;
}

bool reveal_field_layer(QWidget* from, const core::Uuid& owner, const core::Uuid& layer) {
  for (auto* widget = from; widget; widget = widget->parentWidget()) {
    auto* tabs = qobject_cast<QTabWidget*>(widget); if (!tabs) continue;
    for (int i = 0; i < tabs->count(); ++i) {
      auto* page = tabs->widget(i);
      auto areas = page->findChildren<QScrollArea*>(); areas.prepend(qobject_cast<QScrollArea*>(page));
      for (auto* area : areas) if (auto* controls = dynamic_cast<AssignmentControls*>(area); controls && controls->reveal_layer(owner, layer)) {
        tabs->setCurrentIndex(i); return true;
      }
    }
  }
  return false;
}

// A Text Fields list prints a numeric Text Content with Decimals and Decimal sign (data-sources.md
// 9.5). Both are Text settings that step when keyed; every selected Text is edited.
void AssignmentControls::build_text_number_settings(QVBoxLayout& layout) {
  const auto add = [&](std::string_view property, const QString& caption, std::span<const std::string_view> names,
                       std::span<const std::string_view> labels) {
    auto* combo = new QComboBox;
    combo->setObjectName(QString::fromUtf8(property.data(), qsizetype(property.size())));
    combo->setAccessibleName(caption);
    for (std::size_t i = 0; i < names.size(); ++i)
      combo->addItem(QString::fromUtf8(labels[i].data(), qsizetype(labels[i].size())),
                     QString::fromUtf8(names[i].data(), qsizetype(names[i].size())));
    const auto id = std::string(property);
    bind_attribute_help(combo, QString::fromStdString(id));
    auto* key = authored_property_key(editor_, id, [this] { refresh(); committed_(); }, failed_, combo, combo);
    if (key) {
      key->hide();
      value_refreshers_.push_back([key] { key->refresh(); });
    }
    bind_combo_default(combo, 0);
    const auto refresh_value = [this, combo, id] {
      std::optional<std::string> common;
      bool mixed{};
      const auto& document = editor_.session.displayed_document();
      for (const auto& owner : field_owners()) {
        if (!document.find_text(owner)) continue;
        const auto value = core::animation_base_value(document, owner, id);
        const auto* text = value ? std::get_if<std::string>(&*value) : nullptr;
        if (!text) continue;
        if (common && *common != *text) mixed = true;
        common = *text;
      }
      const QSignalBlocker blocker(*combo);
      set_combo_mixed(*combo, mixed || !common, common ? combo->findData(QString::fromStdString(*common)) : -1,
                      QStringLiteral("Mixed"));
    };
    refresh_value();
    value_refreshers_.push_back(refresh_value);
    connect(combo, &QComboBox::activated, combo, [this, combo, id, caption](int index) {
      if (index < 0) return;
      const auto result = editor_.properties.set_properties({{id, combo->itemData(index).toString().toStdString()}},
                                                            caption.toStdString());
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else { refresh(); committed_(); }
    });
    labeled_layer_row(layout, caption, combo);
  };
  add(core::kTextFieldDecimals, QStringLiteral("Decimals"), core::kTextFieldDecimalsNames, core::kTextFieldDecimalsLabels);
  static constexpr std::array<std::string_view, 2> sign_names{"point", "comma"};
  static constexpr std::array<std::string_view, 2> sign_labels{"Point (1.5)", "Comma (1,5)"};
  add(core::kTextFieldDecimalSign, QStringLiteral("Decimal Sign"), sign_names, sign_labels);
}

void AssignmentControls::build_fields(QVBoxLayout& layout, const core::Uuid& owner) {
  const auto* values = assignments(owner);
  if (!values) { setToolTip(QStringLiteral("Select an Effector or modifier")); return; }
  auto* create_row = new QWidget; auto* create_layout = new QHBoxLayout(create_row);
  create_layout->setContentsMargins(0, 0, 0, 0); create_layout->setSpacing(5);
  auto* create = new GroupedComboBox; create->setObjectName(QStringLiteral("CreateFieldType"));
  bind_attribute_help(create, "layer.create_type");
  create->setAccessibleName(QStringLiteral("New Field type")); create->setMinimumContentsLength(7);
  create->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  auto* existing = new QComboBox; existing->setObjectName(QStringLiteral("AssignExistingField"));
  bind_attribute_help(existing, "layer.assign");
  existing->setAccessibleName(QStringLiteral("Assign existing Field"));
  const auto refresh_choices = [this, create, existing] {
    const QSignalBlocker block_create(create), block_existing(existing);
    const auto create_kind = create->currentData(), existing_id = existing->currentData();
    const auto property = std::ranges::find(creation_targets_, "opacity") != creation_targets_.end() ? "opacity" : "";
    const auto owners = field_owners();
    const auto accepts = [&](core::FieldKind kind) {
      return std::ranges::all_of(owners, [&](const auto& target) {
        return core::effect_owner_accepts_field(editor_.session.document(), target, kind, property);
      });
    };
    create->clear();
    for (const auto& entry : kFieldCreationCatalog) if (accepts(entry.kind)) {
      create->addItem(QString::fromLatin1(entry.name), int(entry.kind));
      create->setItemData(create->count() - 1, QStringList{QString::fromLatin1(entry.category)},
                          GroupedComboBox::group_role);
    }
    if (const int index = create->findData(create_kind); index >= 0) create->setCurrentIndex(index);
    existing->clear(); existing->addItem(QStringLiteral("Assign existing…"), QString{});
    for (const auto& field : editor_.session.document().fields()) if (accepts(field.kind))
      existing->addItem(QString::fromStdString(field.name), QString::fromStdString(field.id.text()));
    if (const int index = existing->findData(existing_id); index >= 0) existing->setCurrentIndex(index);
  };
  refresh_choices();
  auto* button = new QPushButton(QStringLiteral("Create && Assign")); button->setObjectName(QStringLiteral("CreateAndAssignField"));
  bind_attribute_help(button, "layer.create");
  button->setAccessibleName(QStringLiteral("Create & Assign"));
  connect(button, &QPushButton::clicked, button, [this, create] {
    const auto selection = assignment_selection();
    const auto objects = editor_.session.inspected_selection();
    const auto effect = editor_.session.selected_effect();
    std::vector<std::pair<core::Uuid, core::Uuid>> parents;
    if (selection.primary && selected_layer_) {
      const auto* primary = assignments(*selection.primary);
      const auto found = primary ? std::ranges::find(*primary, *selected_layer_, &core::FieldAssignment::id)
                                 : std::vector<core::FieldAssignment>::const_iterator{};
      if (primary && found != primary->end()) for (const auto& owner : field_owners()) {
        const auto* layers = assignments(owner); const auto index = std::size_t(found - primary->begin());
        if (!layers || !matching_layer(*layers, index)) continue;
        const auto& anchor = (*layers)[index];
        const auto parent = anchor.kind == core::FieldLayerKind::group ? std::optional{anchor.id} : anchor.parent_id;
        if (parent) parents.emplace_back(owner, *parent);
      }
    }
    const auto result = editor_.fields.create_field(static_cast<core::FieldKind>(create->currentData().toInt()), core::CreationMode::child, creation_targets_, std::move(parents), selection_ ? field_owners() : std::vector<core::Uuid>{});
    if (result.ok) {
      (void)editor_.session.set_selection(objects.ordered, objects.primary, false);
      if (effect) (void)editor_.session.select_effect(effect);
      if (selection.primary) if (const auto* layers = assignments(*selection.primary); layers && !layers->empty()) selected_layer_ = layers->back().id;
    }
    finish(result);
  });
  create_layout->addWidget(create, 1);
  create_layout->addWidget(layer_targets_button(owner, creation_targets_, [this, refresh_choices](auto value) {
    creation_targets_ = std::move(value); refresh_choices();
  }, true));
  create_layout->addWidget(button); layout.addWidget(create_row);
  auto* add_row = new QHBoxLayout;
  connect(existing, &QComboBox::activated, existing, [this, existing] {
    const auto id = existing->currentData().toString(); if (!id.isEmpty()) add_field_layer(core::FieldLayerKind::source, core::Uuid{id.toStdString()});
  });
  auto* add = new MenuButton; add->setText(QStringLiteral("Add Layer")); add->setObjectName(QStringLiteral("AddFieldLayer"));
  bind_attribute_help(add, "layer.add");
  auto* add_menu = new QMenu(add); add->setMenu(add_menu);
  std::vector<QAction*> processors;
  for (auto kind : {core::FieldLayerKind::group, core::FieldLayerKind::remap, core::FieldLayerKind::rescale,
                   core::FieldLayerKind::math, core::FieldLayerKind::clamp, core::FieldLayerKind::invert, core::FieldLayerKind::echo}) {
    auto* action = add_menu->addAction(layer_kind_label(kind));
    connect(action, &QAction::triggered, add, [this, kind] { add_field_layer(kind); });
    processors.push_back(action);
  }
  // A layer that replaces a Text's content or an Image Source takes no processors (data-sources.md 9.5): they change
  // numbers only. Each disabled entry says why.
  if (editor_.session.document().find_text(owner) || editor_.session.document().raster.find_image(owner)) {
    add_menu->setToolTipsVisible(true);
    connect(add_menu, &QMenu::aboutToShow, add_menu, [this, owner, processors] {
      const auto& document = editor_.session.displayed_document();
      const auto* layers = core::field_layers(document, owner);
      const auto* selected = layers && selected_layer_ ? core::find_field_layer(*layers, *selected_layer_) : nullptr;
      const bool text = selected && core::text_valued_layer(document, *selected);
      for (auto* action : processors) {
        action->setEnabled(!text);
        action->setToolTip(text ? attribute_tooltip(QStringLiteral("layer.text_value_processors")) : QString{});
      }
    });
  }
  add_row->addWidget(existing, 1); add_row->addWidget(add); layout.addLayout(add_row);
  auto* tree = new FieldLayerTree; tree->setObjectName(QStringLiteral("FieldLayerList"));
  bind_attribute_help(tree, "layer.list");
  tree->setAccessibleName(QStringLiteral("Fields and processing layers"));
  tree->setEditTriggers(QAbstractItemView::EditKeyPressed); tree->setMinimumHeight(140); tree->setMaximumHeight(300);
  tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  std::map<std::string, QTreeWidgetItem*> items;
  for (std::size_t index = 0; index < values->size(); ++index) {
    const auto& layer = (*values)[index]; auto* item = new QTreeWidgetItem;
    item->setData(0, Qt::UserRole, qulonglong(index)); item->setData(0, Qt::UserRole + 1, QString::fromStdString(layer.id.text()));
    const QString name = !layer.name.empty() ? QString::fromStdString(layer.name) : layer.kind == core::FieldLayerKind::source
        ? QString::fromUtf8(editor_.session.document().name_of(layer.field_id).data(), qsizetype(editor_.session.document().name_of(layer.field_id).size())) : layer_kind_label(layer.kind);
    item->setText(0, name); item->setData(0, kHierarchyNameRole, name);
    item->setData(0, kHierarchyStyledRole, true); item->setData(0, kHierarchyFieldLayerRole, true);
    item->setToolTip(0, layer.kind == core::FieldLayerKind::source ? QStringLiteral("Double-click to select the Field") : layer_kind_label(layer.kind));
    item->setFlags(item->flags() | Qt::ItemIsEditable);
    if (layer.kind != core::FieldLayerKind::group) item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
    if (layer.parent_id && items.contains(layer.parent_id->text())) items.at(layer.parent_id->text())->addChild(item); else tree->addTopLevelItem(item);
    items.emplace(layer.id.text(), item); item->setExpanded(std::ranges::find(collapsed_layers_, layer.id) == collapsed_layers_.end());
    auto* enabled = new QToolButton; enabled->setAutoRaise(true); enabled->setCheckable(true); enabled->setIconSize({14,14});
    enabled->setAccessibleName(QStringLiteral("Enable %1").arg(name));
    enabled->setObjectName(QStringLiteral("FieldLayerEnabled_") + QString::fromStdString(layer.id.text()));
    bind_property_default(enabled, true, [this, index](bool on) { finish(edit_layer(index, [=](auto& layer) { layer.enabled = on; })); });
    bind_layer_key(enabled, index, "enabled");
    auto* mode = new QToolButton; mode->setAutoRaise(true); mode->setIconSize({18, 18}); mode->setFixedSize(25, 25);
    mode->setObjectName(QStringLiteral("FieldLayerMode_") + QString::fromStdString(layer.id.text()));
    mode->setAccessibleName(QStringLiteral("Mask / Value mode")); bind_layer_key(mode, index, "mode");
    int depth = 0; for (auto* parent = item->parent(); parent; parent = parent->parent()) ++depth;
    tree->setRowControls(item, new FieldLayerRowControls(depth, enabled, mode));
    bind_property_default(mode, core::FieldLayerMode::mask, [this, index](auto value) { finish(edit_layer(index, [=](auto& layer) { layer.mode = value; })); });
    const auto refresh = [this, enabled, mode, index, item, kind = layer.kind] {
      const QSignalBlocker blocker(enabled); const auto on = layer_display_value(index, "enabled");
      enabled->setChecked(on && std::get<bool>(*on)); enabled->setProperty("vectoMixed", !on);
      enabled->setIcon(ui_icon(!on ? QStringLiteral("minus") : std::get<bool>(*on) ? QStringLiteral("check") : QStringLiteral("x"),
          {14,14}, !on ? "#858984" : std::get<bool>(*on) ? "#65AA72" : "#C06560"));
      const auto value = layer_display_value(index, "mode"); const bool values = value && std::get<std::int64_t>(*value) == 1;
      mode->setIcon(field_layer_mode_icon(values)); mode->setProperty("vectoMixed", !value);
      mode->setToolTip(!value ? QStringLiteral("Mixed mode — click for Value") : values ? QStringLiteral("Value — click for Mask") : QStringLiteral("Mask — click for Value"));
      const bool arithmetic = kind == core::FieldLayerKind::source || kind == core::FieldLayerKind::math ||
          (kind == core::FieldLayerKind::group && !values);
      const auto blend = layer_display_value(index, "blend");
      item->setData(0, kHierarchyOperationRole, !arithmetic ? QString{} : blend ? QString::fromUtf8(core::field_blend_mode_name(static_cast<core::FieldBlendMode>(std::get<std::int64_t>(*blend))).data()) : QStringLiteral("—"));
    }; refresh(); value_refreshers_.push_back(refresh);
    connect(enabled, &QToolButton::clicked, enabled, [this, index](bool on) { finish(edit_layer(index, [=](auto& layer) { layer.enabled = on; })); });
    connect(mode, &QToolButton::clicked, mode, [this, index] {
      const auto current = layer_display_value(index, "mode"); const auto next = current && std::get<std::int64_t>(*current) == 1 ? core::FieldLayerMode::mask : core::FieldLayerMode::value;
      finish(edit_layer(index, [=, this](auto& layer) { set_layer_mode(layer, next); default_optical_flow_vector_range(layer); }));
    });
  }
  annotate_hierarchy_rows(*tree);
  if (!selected_layer_ || !items.contains(selected_layer_->text())) selected_layer_ = values->empty() ? std::nullopt : std::optional{values->front().id};
  if (selected_layer_) tree->setCurrentItem(items.at(selected_layer_->text()));
  tree->reordered = [this, tree] { apply_field_tree(tree); };
  bind_field_object_drop(tree, owner);
  connect(tree, &QTreeWidget::itemDoubleClicked, tree, [this, owner](QTreeWidgetItem* item, int column) {
    if (column != 0) return; const auto index = item->data(0, Qt::UserRole).toULongLong(); const auto* layers = assignments(owner);
    if (layers && index < layers->size() && (*layers)[index].kind == core::FieldLayerKind::source) finish(editor_.session.set_selection((*layers)[index].field_id));
  });
  connect(tree, &QTreeWidget::itemChanged, tree, [this](QTreeWidgetItem* item, int column) {
    if (column != 0 || item->text(0) == item->data(0, kHierarchyNameRole).toString()) return;
    item->setData(0, kHierarchyNameRole, item->text(0));
    finish(edit_layer(item->data(0, Qt::UserRole).toULongLong(), [&](auto& layer) { layer.name = item->text(0).toStdString(); }));
  });
  connect(tree, &QTreeWidget::itemCollapsed, tree, [this](QTreeWidgetItem* item) { collapsed_layers_.push_back(core::Uuid{item->data(0, Qt::UserRole + 1).toString().toStdString()}); });
  connect(tree, &QTreeWidget::itemExpanded, tree, [this](QTreeWidgetItem* item) { std::erase(collapsed_layers_, core::Uuid{item->data(0, Qt::UserRole + 1).toString().toStdString()}); });
  tree->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tree, &QTreeWidget::customContextMenuRequested, tree, [this, tree](QPoint point) {
    auto* item = tree->itemAt(point); if (!item) return; QMenu menu;
    auto* rename = menu.addAction(QStringLiteral("Rename")); auto* up = menu.addAction(QStringLiteral("Move Up"));
    auto* down = menu.addAction(QStringLiteral("Move Down")); auto* out = menu.addAction(QStringLiteral("Move Out of Group")); out->setEnabled(item->parent());
    menu.addSeparator(); auto* remove = menu.addAction(QStringLiteral("Remove"));
    auto* chosen = menu.exec(tree->viewport()->mapToGlobal(point)); if (!chosen) return;
    if (chosen == rename) { tree->editItem(item, 0); return; }
    auto* parent = item->parent() ? item->parent() : tree->invisibleRootItem(); const int index = parent->indexOfChild(item);
    if (chosen == remove) delete parent->takeChild(index);
    else if (chosen == up && index > 0) parent->insertChild(index - 1, parent->takeChild(index));
    else if (chosen == down && index + 1 < parent->childCount()) parent->insertChild(index + 1, parent->takeChild(index));
    else if (chosen == out && item->parent()) {
      auto* grand = parent->parent() ? parent->parent() : tree->invisibleRootItem(); grand->insertChild(grand->indexOfChild(parent) + 1, parent->takeChild(index));
    } else return;
    apply_field_tree(tree);
  });
  layout.addWidget(tree);
  if (editor_.session.document().find_text(owner)) build_text_number_settings(layout);
  auto* details = new QWidget; auto* details_layout = new QVBoxLayout(details); details_layout->setContentsMargins(0,0,0,0);
  layout.addWidget(details);
  const auto list_refreshers = value_refreshers_.size();
  const auto select = [this, owner, details_layout, list_refreshers](QTreeWidgetItem* item) {
    value_refreshers_.resize(list_refreshers);
    while (auto* old = details_layout->takeAt(0)) { if (old->widget()) { old->widget()->hide(); old->widget()->deleteLater(); } delete old; }
    if (!item) return;
    selected_layer_ = core::Uuid{item->data(0, Qt::UserRole + 1).toString().toStdString()};
    build_layer_properties(*details_layout, owner, item->data(0, Qt::UserRole).toULongLong());
  };
  connect(tree, &QTreeWidget::currentItemChanged, tree, select);
  select(tree->currentItem());
}

void AssignmentControls::bind_field_object_drop(FieldLayerTree* tree, const core::Uuid& primary) {
  // Object Manager selects the dragged object before starting QDrag. Keep the
  // Fields page's original hosts rather than consulting that drag selection.
  std::vector<std::pair<core::Uuid, std::vector<core::FieldAssignment>>> owners;
  for (const auto& id : field_owners()) if (const auto* layers = assignments(id)) owners.emplace_back(id, *layers);
  const auto primary_layers = *assignments(primary);
  tree->acceptsObject = [this, owners](const core::Uuid& id) {
    const auto& document = editor_.session.document();
    if (!document.find_field(id) && !document.find_path(id) && !document.find_primitive(id) && !core::is_image_field_source(document, id)) return false;
    return !owners.empty() && std::ranges::all_of(owners, [&](const auto& owner) {
      return core::field_layers(document, owner.first) &&
          !document.effective_lock(owner.first, core::LockScope::full_branch) &&
          !document.effective_lock(owner.first, core::LockScope::hierarchy);
    });
  };
  tree->droppedObject = [this, owners, primary, primary_layers](const core::Uuid& source, const HierarchyDropLocation& location) {
    std::vector<core::FieldLayerInsertion> destinations;
    const auto parent_index = location.parent.isValid() ? std::optional<std::size_t>{location.parent.data(Qt::UserRole).toULongLong()} : std::nullopt;
    for (const auto& [owner, layers] : owners) {
      if (layers.size() != primary_layers.size()) continue;
      const auto* current = assignments(owner); if (!current || *current != layers) return false;
      bool matches = true;
      const auto parent_row = [](const auto& values, const auto& parent) {
        return parent ? std::ranges::find(values, *parent, &core::FieldAssignment::id) - values.begin() : -1;
      };
      for (std::size_t i = 0; i < layers.size(); ++i)
        matches &= layers[i].kind == primary_layers[i].kind &&
            parent_row(layers, layers[i].parent_id) == parent_row(primary_layers, primary_layers[i].parent_id);
      if (!matches) continue;
      destinations.push_back({owner, parent_index ? std::optional{layers[*parent_index].id} : std::nullopt,
                              static_cast<std::size_t>(location.index)});
    }
    if (destinations.empty()) return false;
    const auto result = editor_.fields.drop_field_object(source, std::move(destinations), creation_targets_);
    if (result.ok) {
      if (const auto* layers = assignments(primary)) for (const auto& layer : *layers)
        if (!core::find_field_layer(primary_layers, layer.id)) { selected_layer_ = layer.id; break; }
      if (parent_index) std::erase(collapsed_layers_, primary_layers[*parent_index].id);
    }
    finish(result); QTimer::singleShot(0, this, [this] { rebuild_fields(); });
    return result.ok;
  };
}

QWidget* AssignmentControls::labeled_layer_row(QVBoxLayout& form, const QString& caption, QWidget* field) {
  auto* row = new QWidget; auto* layout = new QHBoxLayout(row); layout->setContentsMargins(0, 0, 0, 0);
  auto* label = new QLabel(caption, row); label->setBuddy(field);
  label->setMinimumWidth(label->fontMetrics().horizontalAdvance(QStringLiteral("Sampling")) + 8);
  layout->addWidget(label); layout->addWidget(field, 1); form.addWidget(row);
  return row;
}

void AssignmentControls::build_layer_properties(QVBoxLayout& layout, const core::Uuid& owner, std::size_t index) {
  const auto& layer = (*assignments(owner))[index];
  auto* properties = new QWidget; properties->setObjectName(QStringLiteral("FieldLayerProperties"));
  auto* form = new QVBoxLayout(properties); form->setContentsMargins(0, 6, 0, 0);
  auto* heading = new QLabel(layer.name.empty() ? layer_kind_label(layer.kind) : QString::fromStdString(layer.name));
  form->addWidget(heading);
  // A layer GPU particles cannot read is disabled, never a failed simulation (particles-3d.md 7.5).
  const auto& shown_document = editor_.session.displayed_document();
  const auto* owning_group = shown_document.find_group(owner);
  const auto* splat_image = shown_document.raster.find_image(owner);
  const auto particle_owner = (owning_group && owning_group->particles_3d) || (splat_image && splat_image->splat) ||
      (shown_document.physics.find_physics_force(owner) && layer.kind == core::FieldLayerKind::source &&
          core::field_read_in_3d(shown_document, layer.field_id));
  if (particle_owner) {
    QString note;
    if (layer.kind == core::FieldLayerKind::echo) note = QStringLiteral("Echo needs history, which 3D particles do not keep, so this layer is disabled.");
    else if (layer.kind == core::FieldLayerKind::source)
      if (const auto* source = shown_document.find_field(layer.field_id)) {
        const auto reason = core::particle_3d_field_support(*source);
        note = QString::fromUtf8(reason.data(), qsizetype(reason.size()));
      }
    if (!note.isEmpty()) {
      auto* warning = new QLabel(note);
      warning->setObjectName(QStringLiteral("FieldLayerParticleNote"));
      warning->setWordWrap(true);
      form->addWidget(warning);
    }
  }
  auto* modes = new QComboBox; modes->setObjectName(QStringLiteral("FieldLayerMode"));
  modes->setAccessibleName(QStringLiteral("Layer mode")); modes->addItems({QStringLiteral("Mask"), QStringLiteral("Value")});
  bind_combo_default(modes, 0); bind_layer_key(modes, index, "mode");
  const auto refresh_mode = [this, modes, index] {
    const QSignalBlocker blocker(modes); const auto value = layer_display_value(index, "mode");
    modes->setCurrentIndex(value ? int(std::get<std::int64_t>(*value)) : -1);
  }; refresh_mode(); value_refreshers_.push_back(refresh_mode);
  connect(modes, &QComboBox::activated, modes, [this, index](int value) {
    finish(edit_layer(index, [=, this](auto& layer) { set_layer_mode(layer, static_cast<core::FieldLayerMode>(value)); default_optical_flow_vector_range(layer); }));
  }); labeled_layer_row(*form, QStringLiteral("Mode"), modes);
  if (layer.kind == core::FieldLayerKind::source) {
    // One Growth Field can drive several parameters, each reading its own output.
    if (const auto* source = shown_document.find_field(layer.field_id); source && source->kind == core::FieldKind::growth) {
      auto* output = new QComboBox; output->setObjectName(QStringLiteral("FieldLayerGrowthOutput"));
      output->setAccessibleName(QStringLiteral("Output"));
      output->setToolTip(QStringLiteral("What this parameter reads from the Growth Field. Use Field Output follows the "
          "Field's own Output; the others let one Field drive parameters with different outputs."));
      output->addItems({QStringLiteral("Use Field Output"), QStringLiteral("Reveal"), QStringLiteral("Age"), QStringLiteral("Front"),
                        QStringLiteral("Arrival"), QStringLiteral("Speed Map"), QStringLiteral("Direction")});
      const char* const output_tips[]{
          "Read whatever Output the Growth Field is set to.",
          "0 or 1 at the front, softened by the Field's Softness.",
          "Rises from the front back to 100% over the Field's Trail Length; unreached is 0.",
          "A pulse that passes through and fades over the Field's Trail Length.",
          "When the front got there, divided by the Field's Trail Length; 0 until it has.",
          "The rings driving the speed, for checking them.",
          "The angle the front travelled, as 0-1 over the full circle."};
      for (int i = 0; i < output->count(); ++i)
        output->setItemData(i, QString::fromUtf8(output_tips[i]), Qt::ToolTipRole);
      bind_combo_default(output, int(core::FieldAssignment{}.growth_output)); bind_layer_key(output, index, "growth_output");
      const auto refresh_output = [this, output, index] {
        const QSignalBlocker blocker(output); const auto value = layer_display_value(index, "growth_output");
        set_combo_mixed(*output, !value, value ? int(std::get<std::int64_t>(*value)) : -1, QStringLiteral("Mixed"));
      }; refresh_output(); value_refreshers_.push_back(refresh_output);
      connect(output, &QComboBox::activated, output, [this, index](int value) {
        finish(edit_layer(index, [=](auto& item) { item.growth_output = static_cast<core::FieldGrowthOutput>(value); }));
      });
      labeled_layer_row(*form, QStringLiteral("Output"), output);
    }
    // Audio effect Fields sample along one of the inspected clip's Curve Probes. The stored
    // value is a list position, so linked chains resolve each clip's own probe.
    if (find_audio_effect(editor_.session.document(), owner)) {
      auto* probe = new QComboBox; probe->setObjectName(QStringLiteral("FieldLayerProbe"));
      probe->setAccessibleName(QStringLiteral("Curve Probe"));
      probe->setToolTip(QStringLiteral("Which of the clip's Curve Probes samples this Field. Defaults to the first probe."));
      const auto clips = editor_.images.audio_fx_owners();
      const auto probes = clips.empty() ? std::span<const core::AudioCurveProbe>{}
                                        : core::audio_probes(editor_.session.document(), clips.front());
      for (std::size_t i = 0; i < std::max<std::size_t>(probes.size(), 1); ++i)
        probe->addItem(i < probes.size() ? QString::fromStdString(probes[i].name) : QStringLiteral("Probe %1").arg(i + 1));
      bind_combo_default(probe, 0); bind_layer_key(probe, index, "probe_position");
      const auto refresh_probe = [this, probe, index] {
        const QSignalBlocker blocker(probe); const auto value = layer_display_value(index, "probe_position");
        set_combo_mixed(*probe, !value, value ? int(std::get<std::int64_t>(*value)) : -1, QStringLiteral("Mixed"));
      }; refresh_probe(); value_refreshers_.push_back(refresh_probe);
      connect(probe, &QComboBox::activated, probe, [this, index](int value) {
        finish(edit_layer(index, [=](auto& item) { item.probe_position = value; }));
      });
      labeled_layer_row(*form, QStringLiteral("Probe"), probe);
    }
    // Shown regardless of the current hierarchy: outside a Cloner it acts as Same for All. On an
    // Effector it matters only for a Data Source Field's rows: Individual (All Cloners) numbers
    // the clones of nested Cloners consecutively (data-sources.md 9.2).
    const auto data_rows_layer = [&] {
      const auto& document = editor_.session.document();
      const auto* layers = document.find_effector(owner) ? core::field_layers(document, owner) : nullptr;
      if (!layers || index >= layers->size() || (*layers)[index].kind != core::FieldLayerKind::source) return false;
      const auto* field = document.find_field((*layers)[index].field_id);
      return field && field->kind == core::FieldKind::data_source;
    };
    if (core::clone_space_owner(editor_.session.document(), owner) || data_rows_layer()) {
      auto* space = new QComboBox; space->setObjectName(QStringLiteral("FieldLayerCloneSpace"));
      space->setAccessibleName(QStringLiteral("Clones"));
      space->addItems({QStringLiteral("Same for All"), QStringLiteral("Individual"), QStringLiteral("Individual (All Cloners)")});
      space->setToolTip(QStringLiteral("How the clones of a Cloner read this Field. Outside a Cloner this has no effect."));
      space->setItemData(0, QStringLiteral("Every clone gets the same result, read where the original object sits. Fastest."),
                         Qt::ToolTipRole);
      space->setItemData(1, QStringLiteral("Each clone reads the Field at its own position, so clones change across the Field. "
          "Each clone is evaluated separately."), Qt::ToolTipRole);
      space->setItemData(2, QStringLiteral("For Cloners inside Cloners: each clone reads the Field at its final position "
          "through every Cloner. Evaluates every combination of clones. With a single Cloner it matches Individual."),
          Qt::ToolTipRole);
      bind_combo_default(space, int(core::FieldAssignment{}.clone_space)); bind_layer_key(space, index, "clone_space");
      const auto refresh_space = [this, space, index] {
        const QSignalBlocker blocker(space); const auto value = layer_display_value(index, "clone_space");
        set_combo_mixed(*space, !value, value ? int(std::get<std::int64_t>(*value)) : -1, QStringLiteral("Mixed"));
      }; refresh_space(); value_refreshers_.push_back(refresh_space);
      connect(space, &QComboBox::activated, space, [this, index](int value) {
        finish(edit_layer(index, [=](auto& item) { item.clone_space = static_cast<core::FieldCloneSpace>(value); }));
      });
      labeled_layer_row(*form, QStringLiteral("Clones"), space);
    }
    if (const auto modes = core::field_point_modes(editor_.session.document(), owner)) {
      // Item data is the stored FieldPointSampling; Per Object only where the owner offers it.
      auto* points = new QComboBox; points->setObjectName(QStringLiteral("FieldLayerPointSampling"));
      points->setAccessibleName(QStringLiteral("Points"));
      const auto add_mode = [points](QString label, core::FieldPointSampling mode, std::string_view tip) {
        points->addItem(label, int(mode));
        points->setItemData(points->count() - 1, QString::fromUtf8(tip.data(), qsizetype(tip.size())), Qt::ToolTipRole);
      };
      add_mode(QStringLiteral("Default"), core::FieldPointSampling::automatic, modes->default_tip);
      add_mode(QStringLiteral("Whole Object"), core::FieldPointSampling::whole_object, modes->whole_tip);
      if (modes->per_object)
        add_mode(QStringLiteral("Per Object"), core::FieldPointSampling::per_object, "Read once at the center of each "
            "input object, so each object changes as a whole and turns about its own pivot.");
      add_mode(QStringLiteral("Per Point"), core::FieldPointSampling::per_point, modes->point_tip);
      points->setToolTip(QStringLiteral("Where this Field is read: once for everything or at each point. "
          "Counts, seeds and choices always read it for the whole object."));
      bind_combo_default(points, 0); bind_layer_key(points, index, "point_sampling");
      const auto refresh_points = [this, points, index] {
        const QSignalBlocker blocker(points); const auto value = layer_display_value(index, "point_sampling");
        set_combo_mixed(*points, !value, value ? points->findData(int(std::get<std::int64_t>(*value))) : -1,
                        QStringLiteral("Mixed"));
      }; refresh_points(); value_refreshers_.push_back(refresh_points);
      connect(points, &QComboBox::activated, points, [this, points, index](int item) {
        const auto value = static_cast<core::FieldPointSampling>(points->itemData(item).toInt());
        finish(edit_layer(index, [=](auto& layer) { layer.point_sampling = value; }));
      });
      auto* row = labeled_layer_row(*form, QStringLiteral("Points"), points);
      if (modes->detail) {
        auto* detail = new QComboBox; detail->setObjectName(QStringLiteral("FieldLayerPointDetail"));
        detail->setAccessibleName(QStringLiteral("Point detail"));
        detail->addItems({QStringLiteral("Smooth"), QStringLiteral("Fast")});
        detail->setToolTip(QStringLiteral("How much detail Per Point builds. Applies only when this layer is read per point."));
        detail->setItemData(0, QStringLiteral("Straight edges bend with the Field and curves gain points where it varies."),
                            Qt::ToolTipRole);
        detail->setItemData(1, QStringLiteral("Constant cost: only the existing points move, so strong Field changes "
            "look coarser. An object is Fast when any of its Per Point layers is."), Qt::ToolTipRole);
        bind_combo_default(detail, int(core::FieldAssignment{}.point_detail)); bind_layer_key(detail, index, "point_detail");
        const auto refresh_detail = [this, detail, owner, index] {
          const QSignalBlocker blocker(detail); const auto value = layer_display_value(index, "point_detail");
          set_combo_mixed(*detail, !value, value ? int(std::get<std::int64_t>(*value)) : -1, QStringLiteral("Mixed"));
          // Enabled only where this layer is read per point (mixed selections stay editable).
          const auto sampling = layer_display_value(index, "point_sampling");
          const auto* layers = assignments(owner);
          if (!sampling || !layers || index >= layers->size()) { detail->setEnabled(true); return; }
          auto shown = (*layers)[index];
          shown.point_sampling = static_cast<core::FieldPointSampling>(std::get<std::int64_t>(*sampling));
          detail->setEnabled(core::field_layer_point_sampling(editor_.session.document(), owner, shown) ==
                             core::FieldPointSampling::per_point);
        }; refresh_detail(); value_refreshers_.push_back(refresh_detail);
        connect(detail, &QComboBox::activated, detail, [this, index](int value) {
          finish(edit_layer(index, [=](auto& item) { item.point_detail = static_cast<core::FieldPointDetail>(value); }));
        });
        static_cast<QHBoxLayout*>(row->layout())->addWidget(detail, 1);
      }
    }
  }
  if (layer.kind == core::FieldLayerKind::source || layer.kind == core::FieldLayerKind::math || layer.kind == core::FieldLayerKind::group) {
    auto* blend = new QComboBox; blend->setObjectName(QStringLiteral("FieldAssignmentBlend"));
    blend->setAccessibleName(QStringLiteral("Layer arithmetic"));
    for (int i = 0; i <= int(core::FieldBlendMode::power); ++i)
      blend->addItem(QString::fromUtf8(core::field_blend_mode_name(static_cast<core::FieldBlendMode>(i)).data()), i);
    bind_combo_default(blend, int(core::FieldBlendMode::replace)); bind_layer_key(blend, index, "blend");
    auto* blend_row = labeled_layer_row(*form, QStringLiteral("Blend"), blend);
    const auto refresh = [this, blend, blend_row, index, group = layer.kind == core::FieldLayerKind::group] {
      const QSignalBlocker blocker(blend); const auto value = layer_display_value(index, "blend");
      blend->setCurrentIndex(value ? int(std::get<std::int64_t>(*value)) : -1);
      const auto mode = layer_display_value(index, "mode");
      blend_row->setVisible(!group || !mode || std::get<std::int64_t>(*mode) == 0);
      const auto type = layer_display_value(index, "value_type");
      const bool color = mode && std::get<std::int64_t>(*mode) == 1 && type && std::get<std::int64_t>(*type) == 2;
      auto* model = qobject_cast<QStandardItemModel*>(blend->model());
      for (int i = 0; i < blend->count(); ++i)
        model->item(i)->setEnabled(!color || i == int(core::FieldBlendMode::replace) || i == int(core::FieldBlendMode::average));
    }; refresh(); value_refreshers_.push_back(refresh);
    connect(blend, &QComboBox::activated, blend, [this, index](int value) {
      finish(edit_layer(index, [=](auto& layer) {
        layer.blend_mode = static_cast<core::FieldBlendMode>(value);
        if (layer.mode == core::FieldLayerMode::value && layer.kind == core::FieldLayerKind::source &&
            (layer.blend_mode == core::FieldBlendMode::multiply || layer.blend_mode == core::FieldBlendMode::divide) && layer.low == 0 && layer.high == 1) {
          layer.low = 1; layer.high = 2;
        }
      }));
    });
  }
  layer_number(*form, index, "strength", "Strength", &core::FieldAssignment::strength, 0, 1, 100);
  build_typed_layer_properties(*form, owner, index, layer.kind);
  if (layer.kind == core::FieldLayerKind::echo) build_echo_properties(*form, index);
  if (layer.kind == core::FieldLayerKind::source || layer.kind == core::FieldLayerKind::rescale || layer.kind == core::FieldLayerKind::clamp) {
    auto* range = new QWidget; auto* row = new QHBoxLayout(range); row->setContentsMargins(0,0,0,0);
    for (const bool high : {false, true}) {
      auto* column = new QVBoxLayout; layer_number(*column, index, high ? "high" : "low", high ? "To" : "From",
          high ? &core::FieldAssignment::high : &core::FieldAssignment::low); row->addLayout(column);
    }
    form->addWidget(range);
    if (layer.kind == core::FieldLayerKind::source) {
      const auto refresh = [this, range, index] {
        const auto mode = layer_display_value(index, "mode"), type = layer_display_value(index, "value_type");
        range->setVisible((!mode || std::get<std::int64_t>(*mode) == 1) && (!type || std::get<std::int64_t>(*type) == 0));
      }; refresh(); value_refreshers_.push_back(refresh);
    }
  }
  if (layer.kind == core::FieldLayerKind::math) layer_number(*form, index, "high", "Value", &core::FieldAssignment::high);
  if (layer.kind == core::FieldLayerKind::rescale) {
    auto* row = new QHBoxLayout;
    for (const bool high : {false, true}) {
      auto* column = new QVBoxLayout;
      layer_number(*column, index, high ? "input_high" : "input_low", high ? "Input To" : "Input From",
          high ? &core::FieldAssignment::input_high : &core::FieldAssignment::input_low);
      row->addLayout(column);
    }
    form->addLayout(row);
  }
  if (layer.kind == core::FieldLayerKind::remap) {
    const auto apply_remap = [this, owner, index](const auto& points, bool replace) {
          const auto* source = core::field_layers(editor_.session.displayed_document(), owner);
          if (!source || index >= source->size()) return core::ActionResult{false, "Field layer is unavailable"};
          const auto primary = (*source)[index];
          std::vector<std::pair<core::Uuid, std::vector<core::FieldAssignment>>> lists;
          for (const auto& target : field_owners()) {
            const auto* shown = core::field_layers(editor_.session.displayed_document(), target);
            if (!shown || !matching_layer(*shown, index)) continue;
            auto next = *shown;
            auto mapped = core::corresponding_profile_edit(primary.remap, next[index].remap, points,
                target == owner, replace, true, true);
            if (!mapped) return core::ActionResult{false, "Selected remap point has no corresponding interior"};
            next[index].remap = std::move(*mapped); lists.emplace_back(target, std::move(next));
          }
          return editor_.fields.set_field_layer_lists(std::move(lists));
        };
    auto* curve = new SplineProfileEditor(editor_, SplineProfileEditor::Owner::field, owner, "layer.remap",
        layer.remap, 0, 1, {}, [](auto) {}, committed_, preview_, failed_, properties,
        [apply_remap](const auto& points, bool) { return apply_remap(points, false); });
    curve->setWholeProfileApplyCallback([apply_remap](const auto& points, bool) { return apply_remap(points, true); });
    bind_attribute_help(curve, "layer.remap");
    curve->setObjectName(QStringLiteral("FieldLayerRemap")); curve->setAccessibleName(QStringLiteral("Layer F-Curve Remap"));
    curve->setGestureCallbacks({[this] { return numeric_edit_.begin("Edit Field remap"); }, [this] { finish_strength(true); }, [this] { finish_strength(false); }});
    const QPointer<SplineProfileEditor> guarded(curve);
    auto* key = bind_authored_key(editor_, {.animatable=true, .addresses=[this, index, guarded] {
      std::vector<core::AnimationPropertyAddress> addresses;
      if (!guarded) return addresses;
      for (const auto& owner : field_owners()) {
        const auto* layers = assignments(owner); if (!layers || !matching_layer(*layers, index)) continue;
        const auto& layer = (*layers)[index];
        for (std::size_t source = 0; source < guarded->profile().size(); ++source) {
          if (std::ranges::find(guarded->selected_point_ids(), guarded->profile()[source].id) == guarded->selected_point_ids().end()) continue;
          const auto mapped = core::corresponding_profile_index(source, guarded->profile().size(), layer.remap.size());
          if (!mapped) return std::vector<core::AnimationPropertyAddress>{};
          const auto i = *mapped;
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) if (core::profile_animation_field_used(ID, i, layer.remap.size())) addresses.push_back(core::field_layer_address(editor_.session.document(), owner, core::field_layer_property(layer.id, "point." + layer.remap[i].id.text() + "." + ID)));
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
        }
      }
      return addresses;
    }, .compound=true}, committed_, failed_, curve, curve); key->hide();
    value_refreshers_.push_back([this, curve, key, owner, index] {
      const auto* layers = core::field_layers(editor_.session.displayed_document(), owner);
      if (!layers || index >= layers->size()) return;
      const auto& points = (*layers)[index].remap; curve->setProfile(points);
      bool mixed = false, same_topology = true;
      auto shared_count = points.size();
      for (const auto& other : field_owners()) {
        const auto* values = assignments(other); if (!values || !matching_layer(*values, index)) continue;
        auto compared = (*values)[index].remap;
        same_topology &= compared.size() == points.size();
        shared_count = std::min(shared_count, compared.size());
        for (std::size_t i = 0; i < std::min(compared.size(), points.size()); ++i) compared[i].id = points[i].id;
        mixed |= compared != points;
      }
      curve->setCorrespondingPointCount(shared_count, !same_topology);
      curve->setProperty("vectoMixed", mixed); curve->setEnabled(true); curve->update();
      key->refresh();
    }); value_refreshers_.back()(); form->addWidget(curve);
  }
  auto* targets = layer_targets_button(owner, layer.target_properties, [this, index, shared = shared_field_targets(owner)](auto targets) {
    finish(edit_layer(index, [&](const auto& target_owner, auto& layer) {
      if (targets == std::vector<std::string>{"*"}) { layer.target_properties = targets; return; }
      auto selected = layer.target_properties;
      if (selected == std::vector<std::string>{"*"}) {
        selected.clear(); for (const auto& option : modifier_targets(target_owner)) if (option.included_in_all) selected.push_back(option.property);
      }
      std::erase_if(selected, [&](const auto& property) {
        return std::ranges::any_of(shared, [&](const auto& option) { return core::material_field_targets(editor_.session.displayed_document(), target_owner, {option.property}).front() == property; });
      });
      selected.insert(selected.end(), targets.begin(), targets.end()); layer.target_properties = std::move(selected);
    }));
  });
  for (const auto& other : field_owners()) {
    const auto* values = assignments(other);
    if (values && matching_layer(*values, index) && core::material_field_targets(editor_.session.displayed_document(), owner, (*values)[index].target_properties) != layer.target_properties) {
      targets->setProperty("vectoMixed", true); targets->setText(QStringLiteral("Attributes: Mixed"));
    }
  }
  form->addWidget(targets); layout.addWidget(properties);
}

}  // namespace vecto::ui::windows
