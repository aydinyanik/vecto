#include "slice005_controls.hpp"
#include "attribute_help.hpp"
#include "attribute_tabs.hpp"
#include "attribute_tooltips.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/style_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/data_gradient_field.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/published_frame.hpp"
#include "gradient_swatch_link_ui.hpp"
#include "drawing_thumbnails.hpp"
#include "hierarchy_mask_rows.hpp"
#include "hierarchy_tree_style.hpp"
#include "mask_drop_target.hpp"
#include "idle_prebuilder.hpp"
#include "hierarchy_audio_fx.hpp"
#include "node_fx_controls.hpp"
#include "vecto/core/object_capabilities.hpp"

namespace vecto::ui::windows {

const core::ObjectAppearanceIntent* Slice005Controls::editable_appearance(const core::Document& document, const core::Uuid& owner) {
  if (!core::object_capabilities(document, owner).image_effects) return nullptr;
  static const core::ObjectAppearanceIntent empty;
  const auto* appearance = document.appearance.appearance_of(owner);
  return appearance ? appearance : &empty;
}

const core::ObjectAppearanceIntent* Slice005Controls::editable_vector_appearance(
    const core::Document& document, const core::Uuid& owner) {
  // Bones draw only as rig overlays and Gaussian Splats draw their points; neither has a fill,
  // stroke or width to edit.
  const auto* image = document.raster.find_image(owner);
  const bool splat = image && image->splat;
  return document.raster.find_paint_layer(owner) || core::bone_of(document, owner) || splat
             ? nullptr
             : editable_appearance(document, owner);
}

std::vector<core::AppearanceEntrySelection> Slice005Controls::brushSelections() const { return selected_entries(); }

Slice005Controls::Slice005Controls(core::EditorServices& editor, std::function<void()> changed,
                 std::function<void()> previewed,
                 std::function<void(QString)> failed,
                 GradientSampleRequest gradient_sample,
                 ObjectReferenceLookup object_reference_lookup,
                 QWidget* parent, bool scroll_contents,
                  const std::function<void(const QString&)>& progress, bool audio_mode)
  : QWidget(parent), audio_mode_(audio_mode), editor_(editor), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)),
      gradient_sample_(std::move(gradient_sample)),
      object_reference_lookup_(std::move(object_reference_lookup)) {
  QWidget* content = this;
  if (scroll_contents) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName("AppearanceAttributesScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setStyleSheet(standard_scrollbar_theme());
    content = new QWidget(scroll);
    scroll->setWidget(content);
    outer->addWidget(scroll);
  }
  auto* root = new QVBoxLayout(content);
  root->setSizeConstraint(QLayout::SetMinimumSize);
  root->setContentsMargins(6, 6, 6, 6);
  root->setSpacing(5);
  root->setAlignment(Qt::AlignTop);
  if (progress) progress(QStringLiteral("Loading appearance stack..."));
#include "slice005_stack_setup.inc"
  setup_part_tabs();
  configure_audio_category(*add_fx_->menu(), this, editor_, changed_, failed_);
  setup_add_mask_button(add);
  rows_->inspectRequested = [this](QListWidgetItem* row) { inspect_row(row); };
  if (audio_mode_) { stack_heading_->setText("Audio FX"); setup_audio_mode(root); return; }
  parameters_ = new QWidget(content);
  parameters_->setObjectName(QStringLiteral("AppearanceEntryParameters"));
  auto* layout = new QVBoxLayout(parameters_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  root->addWidget(parameters_);
  root->addStretch(1);
  if (progress) progress(QStringLiteral("Loading compositing controls..."));
  common_controls_ = new QWidget(parameters_);
  auto* edit = common_layout_ = new QHBoxLayout(common_controls_);
  edit->setContentsMargins(0, 0, 0, 0);
  edit->setSpacing(5);
  enabled_ = new MixedStateCheckBox(QStringLiteral("Enabled"), this);
  enabled_->setObjectName(QStringLiteral("AppearanceEnabled"));
  bind_check_default(enabled_, core::AppearanceEntry{}.enabled);
  overprint_ = new MixedStateCheckBox(QStringLiteral("Overprint"), this);
  overprint_->setObjectName(QStringLiteral("AppearanceOverprint"));
  overprint_->setAccessibleName(QStringLiteral("Selected appearance overprint"));
  overprint_->setToolTip(QStringLiteral(
      "Print the inks of this paint over what is below instead of knocking it out. "
      "Honored by CMYK PDF export; the canvas does not simulate it."));
  bind_check_default(overprint_, core::AppearanceEntry{}.overprint);
  opacity_ = new vecto::ui::ScrubbableDoubleSpinBox(this);
  opacity_->setRange(0.0, 100.0);
  opacity_->setDecimals(1);
  opacity_->setSingleStep(1.0);
  opacity_->setDefaultValue(100.0);
  opacity_->setScrubStep(4.0);
  opacity_->setAbsoluteRangeScrub(true);
  opacity_->setFieldLabel(QStringLiteral("Opacity"));
  opacity_->setObjectName(QStringLiteral("AppearanceOpacityField"));
  opacity_->setAccessibleName(QStringLiteral("Selected appearance opacity"));
  edit->addWidget(enabled_);
  appearance_blend_ = new BlendModeButton(this);
  appearance_blend_->setObjectName(QStringLiteral("AppearanceBlendMode"));
  appearance_blend_->setAllowPassThrough(false);
  appearance_blend_->setDefaultValue(core::AppearanceEntry{}.blend_mode);
  edit->addWidget(appearance_blend_, 1);
  edit->addWidget(opacity_, 1);
  layout->addWidget(common_controls_);
  appearance_blend_->setCallbacks(
      [this](core::BlendMode mode) {
        core::AppearanceProperties properties; properties.blend_mode = mode;
        stream_selected(properties);
      },
      [this] { cancel_parameter_gesture(); },
      [this](core::BlendMode mode) {
        if (editor_.session.transaction_active()) finish_parameter_gesture();
        else {
          core::AppearanceProperties properties; properties.blend_mode = mode;
          edit_selected(properties);
        }
      });
#include "slice005_color_session_setup.inc"
  for (auto** slot : {&fill_slot_, &stroke_slot_}) {
    *slot = new QVBoxLayout;
    (*slot)->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(*slot);
  }
  IdlePrebuilder::shared().enqueue(this, [this] { (void)fill_settings(); });
  IdlePrebuilder::shared().enqueue(this, [this] { (void)stroke_settings(); });

  if (progress) progress(QStringLiteral("Loading effect settings..."));
  auto* fx_settings_layout = setup_inspection_groups(layout);
#include "slice005_fx_parameter_setup.inc"
  advanced_effect_ = new AdvancedEffectControls(
      editor_, [this](core::EffectType type) { return selected_effects_of_type(type); },
      changed_, previewed_, failed_, fx_settings_group_, progress);
  edit->addWidget(advanced_effect_->commonControls(), 2);
  static_cast<QHBoxLayout*>(radius_row_->layout())->addWidget(advanced_effect_->spreadRow(), 1);
  compositing_group_->layout()->addWidget(advanced_effect_->groupBehaviorControls());
  fx_settings_layout->addWidget(advanced_effect_, 0, Qt::AlignTop);

  if (progress) progress(QStringLiteral("Binding appearance controls..."));
  connect(add_fill_, &QPushButton::clicked, this, [this] {
    add_entry(core::AppearanceEntryKind::fill);
  });
  connect(add_stroke_, &QPushButton::clicked, this, [this] {
    add_entry(core::AppearanceEntryKind::stroke);
  });
  connect(add_style_, &QPushButton::clicked, this, [this] {
    const auto owner = primary_owner();
    if (!owner) return fail(QStringLiteral("Select a drawable before adding Style"));
    complete(editor_.styles.add_style_tag(*owner));
  });
  connect(rows_, &QListWidget::customContextMenuRequested, this,
          [this](const QPoint& position) { show_row_context_menu(position); });
  connect(rows_, &QListWidget::currentItemChanged, this,
          [this](QListWidgetItem* current, QListWidgetItem*) {
    // clear() emits currentItemChanged while refresh() is rebuilding the list.
    // Never let that transient null selection end the refresh guard or start edits.
    if (!refreshing_) {
      select_row(current);
      if (entry_selection_changed_) entry_selection_changed_(selected_entry());
    }
  });
  connect(rows_, &QListWidget::itemClicked, this, [this](QListWidgetItem*) {
    if (!refreshing_ && entry_selection_changed_) entry_selection_changed_(selected_entry());
  });
  connect(rows_, &QListWidget::itemSelectionChanged, this,[this] {
    if (!refreshing_) select_row(rows_->currentItem());
  });
  connect(overprint_, &QCheckBox::clicked, this, [this](bool value) {
    if (refreshing_) return;
    QTimer::singleShot(0, this, [this, value] {
      core::AppearanceProperties properties; properties.overprint = value;
      edit_selected(properties);
    });
  });
  connect(enabled_, &QCheckBox::clicked, this, [this](bool value) {
    if (refreshing_) return;
    QTimer::singleShot(0, this, [this, value] {
      if (selected_effect()) {
        core::EffectProperties properties; properties.enabled = value;
        edit_selected_effect(properties);
      } else {
        core::AppearanceProperties properties; properties.enabled = value;
        edit_selected(properties);
      }
    });
  });
  connect(opacity_, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
          [this](double value) {
    if (refreshing_) return;
    if (selected_effect()) {
      core::EffectProperties properties; properties.shadow_opacity = value / 100.0;
      stream_selected_effect(properties);
    } else {
      core::AppearanceProperties properties; properties.opacity = value / 100.0;
      stream_selected(properties);
    }
  });
  connect(blur_radius_, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
          [this](double value) {
    if (refreshing_ || !selected_effect()) return;
    core::EffectProperties properties; properties.blur_radius = value;
    stream_selected_effect(properties);
  });
  connect(shadow_x_, qOverload<double>(&QDoubleSpinBox::valueChanged), this,[this](double value) {
    if (!refreshing_ && selected_effect()) stream_selected_effect({.shadow_offset_x=value});
  });
  connect(shadow_y_, qOverload<double>(&QDoubleSpinBox::valueChanged), this,[this](double value) {
    if (!refreshing_ && selected_effect()) stream_selected_effect({.shadow_offset_y=value});
  });
  for (auto* field : {blur_radius_, shadow_x_, shadow_y_, opacity_}) {
    field->setEditingCanceledCallback([this] { cancel_parameter_gesture(); });
    connect(field, &QDoubleSpinBox::editingFinished, this,
            [this] { finish_parameter_gesture(); });
  }
  connect(unique_, &QPushButton::clicked, this, [this] {
    const auto tag = selected_tag();
    if (!tag) return fail(QStringLiteral("Choose a linked Style row"));
    complete(editor_.styles.make_style_unique(*tag));
  });
  auto* toggle_shortcut = new QShortcut(QKeySequence(Qt::Key_Space), this);
  toggle_shortcut->setContext(Qt::WidgetWithChildrenShortcut);
  connect(toggle_shortcut, &QShortcut::activated, this, [this] {
    if (qobject_cast<QLineEdit*>(QApplication::focusWidget())) return;
    if (const auto selected = selected_effect()) {
      const auto* effects = editor_.session.displayed_document().effects.effect_entries(selected->definition, selected->effect);
      const auto found = effects ? std::ranges::find(*effects, selected->effect,
                                                     &core::EffectEntry::id)
                                 : std::vector<core::EffectEntry>::const_iterator{};
      if (effects && found != effects->end() && found->type != core::EffectType::unknown)
        complete(editor_.effects.set_effect_enabled(selected->definition, selected->effect,
                                            !found->enabled));
    }
  });
  auto* delete_shortcut = new QShortcut(QKeySequence::Delete, this);
  delete_shortcut->setContext(Qt::WidgetWithChildrenShortcut);
  connect(delete_shortcut, &QShortcut::activated, this, [this] {
    if (!qobject_cast<QLineEdit*>(QApplication::focusWidget())) delete_selected();
  });
  refresh();
}

void Slice005Controls::select_kind(core::AppearanceEntryKind kind) {
  for (int index = 0; index < rows_->count(); ++index) {
    auto* row = rows_->item(index);
    if (row->data(Qt::UserRole).toString() == QStringLiteral("entry") &&
        row->data(Qt::UserRole + 6).toInt() == static_cast<int>(kind)) {
      rows_->clearSelection();
      rows_->setCurrentItem(row, QItemSelectionModel::ClearAndSelect);
      rows_->scrollToItem(row, QAbstractItemView::PositionAtCenter);
      return;
    }
  }
}

void Slice005Controls::refresh_effect_selection(const std::vector<core::EffectSelection>& effects) {
  refreshing_ = true;
  rows_->clearSelection();
  refreshing_ = false;
  refresh();
  refreshing_ = true;
  for (int i = 0; i < rows_->count(); ++i) {
    auto* row = rows_->item(i);
    row->setSelected(row->data(Qt::UserRole).toString() == QStringLiteral("effect") &&
        std::ranges::any_of(effects, [&](const auto& effect) {
          return row->data(Qt::UserRole + 1).toString().toStdString() == effect.definition.text() &&
              row->data(Qt::UserRole + 3).toString().toStdString() == effect.effect.text();
        }));
  }
  refreshing_ = false;
  select_row(rows_->currentItem());
}

void Slice005Controls::refresh() {
  if (audio_mode_) { refresh_audio_mode(); return; }
  settle_parameter_gesture_after_selection_change();
  // A selected image-chain node lists its chain instead of the object's stack.
  const auto list = graph_list_head();
  const auto scope = rasterize_scope();
  const bool keep_selection = editor_.session.selected_effect() == current_effect_;
  // QListWidget rows are disposable presentation. Preserve the current
  // authoritative entry/effect identity before rebuilding them so a property
  // edit cannot collapse the settings UI or move focus to another stack row.
  if (const auto effect = editor_.session.selected_effect(); effect && host_effect_inspector_) {
    // A fill of the inspected Rasterize node stays current while the node stays selected.
    const auto entry = scope ? selected_entry() : std::nullopt;
    if (entry && entry->target == *scope) {
      current_entry_ = entry;
      current_effect_.reset();
    } else {
      current_effect_ = effect;
      current_entry_.reset();
    }
  } else {
    // An object/tag navigation may have cleared the effect selection. Never
    // resurrect it from a disposable list row while refreshing Attributes.
    current_effect_.reset();
    if (const auto entry = selected_entry()) current_entry_ = entry;
  }
  refreshing_ = true;
  QStringList selected_ids;
  for (const auto* selected : rows_->selectedItems()) {
    const auto id=selected->data(Qt::UserRole+3).toString();
    if (keep_selection && !id.isEmpty()) selected_ids.push_back(id);
  }
  rows_->clear();
  const auto owner = primary_owner();
  const auto* appearance = owner ? editable_appearance(editor_.session.document(), *owner) : nullptr;
  const bool active = appearance != nullptr;
  const bool paint_layer = owner && editor_.session.document().raster.find_paint_layer(*owner);
  const auto selection_count = editor_.session.inspected_selection().ordered.size();
  rows_->setAccessibleDescription(selection_count > 1
      ? QStringLiteral("%1 objects selected; rows show the primary object's stack. Fill and Stroke edits apply to the matching entry of every selected object.")
            .arg(selection_count)
      : QStringLiteral("Appearance rows are listed in top-to-bottom processing order"));
  for (auto* control : {add_fill_, add_stroke_, add_style_}) control->setEnabled(active && !paint_layer);
   // Unsimulated Groups and Circle Packers keep FX only; fluid tags produce their own surface,
   // and a Live Fill draws its region with its own Fill and Stroke.
  const auto* packer = owner ? editor_.session.document().find_generate_modifier(*owner) : nullptr;
  const auto* owner_group = owner ? editor_.session.document().find_group(*owner) : nullptr;
  if (owner && ((owner_group && !owner_group->filter_layer && !owner_group->live_paint &&
                 !editor_.session.document().physics.fluid(*owner)) ||
                (packer && packer->kind == core::GenerateModifierKind::circle_packing)))
    for (auto* control : {add_fill_, add_stroke_, add_style_}) control->setEnabled(false);
  const bool stroke_only = !editor_.session.inspected_selection().ordered.empty() && std::ranges::all_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
    const auto* generate = editor_.session.document().find_generate_modifier(id);
    return generate && generate->kind == core::GenerateModifierKind::trail;
  });
  add_fill_->setVisible(!stroke_only && !paint_layer);
  add_stroke_->setVisible(!paint_layer);
  add_style_->setVisible(!paint_layer);
  add_fx_->setEnabled(active);
  refresh_part_tabs(owner, list.has_value());
  // A listed chain adds only a Rasterize head's own fills and strokes.
  stack_heading_->setText(QStringLiteral("Appearance"));
  if (list) {
    const auto* member = scope
        ? core::graph_appearance_member(editor_.session.document(), scope->id, scope->node) : nullptr;
    bind_attribute_help(stack_heading_, member && member->type == core::EffectType::set_appearance
                                            ? QStringLiteral("NodeGraphSetAppearanceFills")
                                        : scope ? QStringLiteral("NodeGraphRasterizeFills")
                                                : QStringLiteral("NodeGraphImageChain"));
  } else if (!stack_heading_->toolTip().isEmpty()) {
    clear_attribute_help(stack_heading_);
  }
  if (list) {
    for (auto* control : {add_fill_, add_stroke_}) {
      control->setVisible(scope.has_value());
      control->setEnabled(true);
    }
    add_style_->setVisible(false);
  }
  if (add_mask_) add_mask_->setVisible(!list);
  add_fx_->setVisible(!list);
  unique_->setVisible(!list);
  if (!appearance) {
    auto* row = new QListWidgetItem(QStringLiteral("No selected drawable · appearance unavailable"), rows_);
    row->setFlags(Qt::NoItemFlags);
    rows_->setAccessibleDescription(QStringLiteral("Select a drawable to edit appearance"));
    resize_rows_to_contents();
    set_edit_enabled(false);
    refreshing_ = false;
    update_inspection_layout();
    return;
  }
  // Node-graph content never lists in the object's stack.
  if (!list) {
    if (!paint_layer && (!style_scope_ || editor_.session.selected_effect()))
      append_entries({core::AppearanceOwnerKind::base, appearance->owner},
                     appearance->base_entries, QStringLiteral("Base"), std::nullopt);
    for (const auto& tag_id : appearance->style_tags) {
      if (style_scope_ && !editor_.session.selected_effect() && tag_id != *style_scope_) continue;
      const auto* tag = editor_.session.document().appearance.find_style_tag(tag_id);
        if (!tag || core::audio_fx_definition(editor_.session.document(), tag_id)) continue;
      const auto owners = editor_.session.document().appearance.style_owner_count(tag->definition);
      const auto* definition = editor_.session.document().appearance.find_style_definition(tag->definition);
      const bool has_fx = definition && !definition->effects.empty();
      if (rows_->count() > 0) rows_->addStyleDivider();
      auto* badge = new QListWidgetItem(rows_);
      QStringList details;
      if (!tag->enabled) details.append(QStringLiteral("Bypassed"));
      if (owners > 1) details.append(QStringLiteral("%1 linked objects").arg(owners));
      AppearanceRowsList::setRowPresentation(badge,
          has_fx ? QStringLiteral("Effects") : QStringLiteral("Style"), QStringLiteral("layers"),
          0, tag->enabled, details.join(QStringLiteral(" · ")));
      badge->setData(Qt::UserRole, QStringLiteral("tag"));
      badge->setFlags(badge->flags() | Qt::ItemIsDropEnabled);
      badge->setData(Qt::UserRole + 1, QString::fromStdString(tag->id.text()));
      badge->setData(Qt::AccessibleTextRole, QStringLiteral("Style tag, %1 owners, %2")
          .arg(owners).arg(tag->enabled ? QStringLiteral("enabled") : QStringLiteral("disabled")));
      badge->setToolTip(badge->data(Qt::AccessibleTextRole).toString());
      if (definition) {
        if (!paint_layer)
          append_entries({core::AppearanceOwnerKind::style_definition, definition->id},
                         definition->entries, QStringLiteral("  Style"), tag->id);
        append_effects(*definition, tag->id);
      }
      else {
        auto* warning = new QListWidgetItem(QStringLiteral("  ⚠ Missing Style definition"), rows_);
        warning->setFlags(Qt::ItemIsEnabled);
      }
    }
  }
  if (list) {
    append_graph_list(*list);
  } else {
    // Hidden rows for the FX nodes of the object's own graphs (procedural-materials.md, section 4.2).
    if (owner) append_graph_effects(*owner);
  }
  if (!list && part_scope_ && std::ranges::none_of(appearance->base_entries, [&](const core::AppearanceEntry& entry) {
        return entry.part == core::AppearancePart::all || entry.part == *part_scope_;
      })) {
    auto* row = new QListWidgetItem(QStringLiteral("No %1 paint · use Add Fill or Add Stroke")
        .arg(part_tabs_->tabText(part_tabs_->currentIndex())), rows_);
    row->setFlags(Qt::ItemIsEnabled);
  } else if (!list && appearance->base_entries.empty() && appearance->style_tags.empty()) {
    auto* row = new QListWidgetItem(paint_layer ? QStringLiteral("No effects · use Add FX")
        : stroke_only ? QStringLiteral("Transparent · use Add Stroke")
                      : QStringLiteral("Transparent · use Add Fill or Add Stroke"), rows_);
    row->setFlags(Qt::ItemIsEnabled);
  }
  for (int i=0;i<rows_->count();++i)
    if (selected_ids.contains(rows_->item(i)->data(Qt::UserRole+3).toString())) rows_->item(i)->setSelected(true);
  resize_rows_to_contents();
  auto* current = rows_->currentItem();
  refreshing_ = false;
  if (current) {
    // Keep the active editor enabled and visible while refreshing values.
    // Temporarily hiding/disabling it transfers Qt focus to Add Style and
    // aborts active scrub or button gestures.
    select_row(current);
  } else {
    set_edit_enabled(false);
    if (fill_settings_) fill_settings_->setEntry(nullptr);
    if (stroke_settings_) stroke_settings_->setEntry(nullptr);
    blur_radius_->setVisible(false); radius_row_->setVisible(false); shadow_x_->setVisible(false);
    shadow_y_->setVisible(false); shadow_color_->setVisible(false);
    opacity_->setVisible(true); advanced_effect_->setEffect(nullptr);
  }
  update_inspection_layout();
}

void Slice005Controls::resize_rows_to_contents() {
  int height = rows_->frameWidth() * 2;
  for (int index = 0; index < rows_->count(); ++index)
    height += std::max(rows_->item(index)->data(Qt::UserRole).toString() == QStringLiteral("divider") ? 9 : 24,
                       rows_->sizeHintForRow(index));
  // A row of empty list below an FX stack: the drop target that leaves a group ending it.
  for (int index = 0; index < rows_->count(); ++index)
    if (rows_->item(index)->data(Qt::UserRole).toString() == QStringLiteral("effect")) {
      height += 24;
      break;
    }
  rows_->setFixedHeight(std::max(28, height));
  rows_->syncRowControls();
  updateGeometry();
}

std::optional<core::Uuid> Slice005Controls::primary_owner() const {
  const auto& selection = editor_.session.inspected_selection();
  const auto eligible = [&](const auto& id) { return editable_appearance(editor_.session.document(), id); };
  if (selection.primary && eligible(*selection.primary)) return selection.primary;
  for (const auto& id : selection.ordered) if (eligible(id)) return id;
  return std::nullopt;
}

void Slice005Controls::append_entries(const core::AppearanceTarget& target,
                    const std::vector<core::AppearanceEntry>& entries,
                    const QString& prefix, std::optional<core::Uuid> tag) {
  for (std::size_t index = 0; index < entries.size(); ++index) {
    const auto& entry = entries[index];
    // A part subtab lists its own entries and those painting every part.
    if (part_scope_ && target.kind == core::AppearanceOwnerKind::base && entry.part != core::AppearancePart::all &&
        entry.part != *part_scope_) continue;
    const QString kind = entry.kind == core::AppearanceEntryKind::fill
        ? QStringLiteral("Fill") : QStringLiteral("Stroke");
    auto* row = new QListWidgetItem(rows_);
    AppearanceRowsList::setRowPresentation(row, kind,
        entry.kind == core::AppearanceEntryKind::fill ? QStringLiteral("droplet") : QStringLiteral("paintbrush"),
        tag ? 1 : 0, entry.enabled, entry.enabled ? QString{} : QStringLiteral("Bypassed"));
    row->setData(Qt::UserRole, QStringLiteral("entry"));
    row->setData(Qt::UserRole + 1, QString::fromStdString(target.id.text()));
    row->setData(Qt::UserRole + 2, static_cast<int>(target.kind));
    row->setData(Qt::UserRole + 3, QString::fromStdString(entry.id.text()));
    row->setData(Qt::UserRole + 4, static_cast<qulonglong>(index));
    row->setData(Qt::UserRole + 5, tag ? QString::fromStdString(tag->text()) : QString{});
    row->setData(Qt::UserRole + 6, static_cast<int>(entry.kind));
    row->setData(kAppearanceTargetNodeRole, QString::fromStdString(target.node.text()));
    row->setData(Qt::AccessibleTextRole, prefix + QStringLiteral(" ") + kind +
        QStringLiteral(", processing position %1").arg(index + 1));
    row->setToolTip(row->data(Qt::AccessibleTextRole).toString());
    if (const auto owner = primary_owner()) {
      // Masks aimed at this Fill or Stroke show as chips.
      auto chips = mask_chip_values(editor_.session.document(), *owner, entry.id);
      if (!chips.isEmpty()) {
        row->setToolTip(mask_chip_tooltip(chips));
        row->setData(kHierarchyMaskChipsRole, std::move(chips));
      }
    }
    const core::AppearanceEntrySelection selection{target, entry.id};
    if (current_entry_ && *current_entry_ == selection) rows_->setCurrentItem(row);
  }
}

std::optional<core::AppearanceEntrySelection> Slice005Controls::selected_entry() const {
  const auto* row = rows_->currentItem();
  if (!row || row->data(Qt::UserRole).toString() != QStringLiteral("entry")) return std::nullopt;
  return core::AppearanceEntrySelection{
      {static_cast<core::AppearanceOwnerKind>(row->data(Qt::UserRole + 2).toInt()),
       core::Uuid{row->data(Qt::UserRole + 1).toString().toStdString()},
       core::Uuid{row->data(kAppearanceTargetNodeRole).toString().toStdString()}},
      core::Uuid{row->data(Qt::UserRole + 3).toString().toStdString()}};
}

// A primary Fill or Stroke row also edits the matching entry of every other selected
// object: the entry of the same kind at the same position among that kind's entries.
std::vector<core::AppearanceEntrySelection> Slice005Controls::selected_entries() const {
  std::vector<core::AppearanceEntrySelection> result;
  auto rows = rows_->selectedItems();
  if (rows.empty() && rows_->currentItem()) rows.push_back(rows_->currentItem());
  for (const auto* row : rows) {
    if (row->data(Qt::UserRole).toString() != QStringLiteral("entry")) continue;
    result.push_back({
        {static_cast<core::AppearanceOwnerKind>(row->data(Qt::UserRole + 2).toInt()),
         core::Uuid{row->data(Qt::UserRole + 1).toString().toStdString()},
         core::Uuid{row->data(kAppearanceTargetNodeRole).toString().toStdString()}},
        core::Uuid{row->data(Qt::UserRole + 3).toString().toStdString()}});
  }
  const auto& document = editor_.session.document();
  const auto primary = primary_owner();
  const auto* own = primary ? editable_vector_appearance(document, *primary) : nullptr;
  if (!own) return result;
  const auto matching = [](const std::vector<core::AppearanceEntry>& entries, core::AppearanceEntryKind kind, std::size_t ordinal)
      -> const core::AppearanceEntry* {
    for (const auto& entry : entries)
      if (entry.kind == kind && ordinal-- == 0) return &entry;
    return nullptr;
  };
  for (std::size_t i = 0, rows_selected = result.size(); i < rows_selected; ++i) {
    const auto selection = result[i];
    if (selection.target.kind != core::AppearanceOwnerKind::base || selection.target.id != own->owner) continue;
    const auto found = std::ranges::find(own->base_entries, selection.entry, &core::AppearanceEntry::id);
    if (found == own->base_entries.end()) continue;
    const auto ordinal = static_cast<std::size_t>(std::ranges::count_if(own->base_entries.begin(), found,
        [&](const auto& entry) { return entry.kind == found->kind; }));
    for (const auto& id : editor_.session.inspected_selection().ordered) {
      const auto* other = editable_vector_appearance(document, id);
      if (!other || other->owner == own->owner) continue;
      if (const auto* entry = matching(other->base_entries, found->kind, ordinal)) {
        const core::AppearanceEntrySelection peer{{core::AppearanceOwnerKind::base, other->owner}, entry->id};
        if (std::ranges::find(result, peer) == result.end()) result.push_back(peer);
      }
    }
  }
  return result;
}

std::optional<core::Uuid> Slice005Controls::selected_tag() const {
  const auto* row = rows_->currentItem();
  if (!row) return style_scope_;
  QString id;
  if (row->data(Qt::UserRole).toString() == QStringLiteral("tag"))
    id = row->data(Qt::UserRole + 1).toString();
  else id = row->data(Qt::UserRole + 5).toString();
  return id.isEmpty() ? std::nullopt : std::optional<core::Uuid>{core::Uuid{id.toStdString()}};
}

void Slice005Controls::select_row(QListWidgetItem* row) {
  refreshing_ = true;
  const auto& sampled=editor_.session.displayed_document();
  if (!row) {
    set_edit_enabled(false);
    blur_radius_->setVisible(false); radius_row_->setVisible(false); shadow_x_->setVisible(false);
    shadow_y_->setVisible(false); shadow_color_->setVisible(false);
    opacity_->setVisible(true); advanced_effect_->setEffect(nullptr);
    refreshing_ = false;
    update_inspection_layout();
    return;
  }
  const auto selected = selected_entry();
  const auto effect_selection = selected_effect();
  if (selected) {
    // A Rasterize node's fill selects that node, so its chain stays listed.
    if (selected->target.kind == core::AppearanceOwnerKind::graph_node)
      select_graph_node({selected->target.id, selected->target.node});
    else
      (void)editor_.session.select_effect(std::nullopt);
    current_entry_ = selected;
    current_effect_.reset();
  } else if (effect_selection) {
    current_effect_ = effect_selection;
    current_entry_.reset();
    // A graph FX row selects its node, which shows its settings under the chain.
    if (row->data(kAppearanceGraphRowRole).toBool()) select_graph_node(*effect_selection);
  } else {
    current_entry_.reset();
    current_effect_.reset();
  }
  set_edit_enabled(selected.has_value() || effect_selection.has_value());
  const auto effect_type = effect_selection
      ? static_cast<core::EffectType>(row->data(Qt::UserRole + 6).toInt())
      : core::EffectType::unknown;
  const bool spatial = effect_type == core::EffectType::high_pass || effect_type == core::EffectType::gaussian_blur ||
      effect_type == core::EffectType::lens_blur ||
      (core::effect_category(effect_type) == core::EffectCategory::light_and_shadow &&
       !core::light_effect_without_shadow(effect_type) && effect_type != core::EffectType::spectral_refraction);
  const bool offset = core::supports_shadow_offset(effect_type);
  const bool light = core::effect_category(effect_type) ==
      core::EffectCategory::light_and_shadow && !core::light_effect_without_shadow(effect_type) &&
      effect_type != core::EffectType::spectral_refraction;
  blur_radius_->setVisible(effect_selection && spatial);
  radius_row_->setVisible(effect_selection && spatial);
  shadow_x_->setVisible(effect_selection && offset);
  shadow_y_->setVisible(effect_selection && offset);
  shadow_color_->setVisible(effect_selection && light && effect_type!=core::EffectType::exponential_glow);
  refresh_inner_shadow_switch(sampled, effect_selection ? effect_type : core::EffectType::unknown);
  opacity_->setVisible(!effect_selection || (light && !core::is_radiance_effect(effect_type)));
  appearance_blend_->setVisible(selected.has_value());
  overprint_row_->setVisible(selected.has_value() && !effect_selection);
  if (selected) {
    advanced_effect_->setEffect(nullptr);
    const auto* entries = sampled.appearance.appearance_entries(selected->target);
    const auto found = entries ? std::ranges::find(*entries, selected->entry,
                                                   &core::AppearanceEntry::id)
                               : std::vector<core::AppearanceEntry>::const_iterator{};
    if (entries && found != entries->end()) {
      enabled_->setChecked(found->enabled);
      bool enabled_mixed=false;
      for(const auto& address:appearance_compositing_addresses("enabled"))
        if(const auto value=core::animation_base_value(sampled,address.owner,address.property))
          if(const auto* state=std::get_if<bool>(&*value)) enabled_mixed|=*state!=found->enabled;
      enabled_->setCheckState(enabled_mixed ? Qt::PartiallyChecked : found->enabled ? Qt::Checked : Qt::Unchecked);
      bool overprint_mixed=false;
      for(const auto& address:appearance_compositing_addresses("overprint"))
        if(const auto value=core::animation_base_value(sampled,address.owner,address.property))
          if(const auto* state=std::get_if<bool>(&*value)) overprint_mixed|=*state!=found->overprint;
      overprint_->setCheckState(overprint_mixed ? Qt::PartiallyChecked : found->overprint ? Qt::Checked : Qt::Unchecked);
      opacity_->setDefaultValue(100.0);
      opacity_->setValue(found->opacity * 100.0);
      show_component_numeric_mixed(*opacity_,sampled,appearance_compositing_addresses("opacity"),100.0);
      const auto blend = found->blend_mode;
      bool blend_mixed = false;
      for (const auto& selection : selected_entries()) {
        const auto* selected_values =
            sampled.appearance.appearance_entries(selection.target);
        const auto selected_value = selected_values ? std::ranges::find(
            *selected_values, selection.entry, &core::AppearanceEntry::id)
            : std::vector<core::AppearanceEntry>::const_iterator{};
        if (selected_values && selected_value != selected_values->end() &&
            selected_value->blend_mode != blend) blend_mixed = true;
      }
      appearance_blend_->setMode(blend, blend_mixed);
      // The displayed document already composes whole-color and component tracks.
      // A gradient linked to a swatch shows the swatch's stops (SWATCH-002).
      const auto shown = displayed_gradient_entry(editor_, selected->target.id, *found);
      if (fill_settings_ || shown.kind == core::AppearanceEntryKind::fill) fill_settings().setEntry(&shown);
      const auto gradient_capable = [this](const core::Uuid& owner) {
        return editor_.session.document().find_path(owner) != nullptr ||
            editor_.session.document().find_primitive(owner) != nullptr;
      };
      bool gradient_eligible = false;
      if (selected->target.kind == core::AppearanceOwnerKind::base) {
        gradient_eligible = gradient_capable(selected->target.id);
      } else {
        const auto owners = editor_.session.document().appearance.style_owners(selected->target.id);
        gradient_eligible = !owners.empty() &&
            std::ranges::all_of(owners, gradient_capable);
      }
      if (stroke_settings_ || shown.kind == core::AppearanceEntryKind::stroke)
        stroke_settings().setEntry(&shown, gradient_eligible);
    }
  } else if (effect_selection) {
    if (fill_settings_) fill_settings_->setEntry(nullptr);
    if (stroke_settings_) stroke_settings_->setEntry(nullptr);
    const auto* effects = sampled.effects.effect_entries(effect_selection->definition, effect_selection->effect);
    const auto found = effects ? std::ranges::find(*effects, effect_selection->effect,
                                                   &core::EffectEntry::id)
                               : std::vector<core::EffectEntry>::const_iterator{};
    if (effects && found != effects->end()) {
#include "slice005_projected_shadow_defaults.inc"
      enabled_->setChecked(found->enabled); blur_radius_->setValue(found->blur_radius);
      shadow_x_->setValue(found->shadow_offset.x); shadow_y_->setValue(found->shadow_offset.y);
      opacity_->setDefaultValue(60.0);
      opacity_->setValue(found->shadow_opacity * 100.0);
      shadow_color_->setColor(found->shadow_color);
      set_shadow_color_default(found->type);
      const auto light_selections = selected_effects(true);
      const bool mixed_light_color = std::ranges::any_of(
          light_selections, [&](const core::EffectSelection& selection) {
            const auto* selected_values = sampled.effects.effect_entries(selection.definition, selection.effect);
            const auto selected_value = selected_values ? std::ranges::find(
                *selected_values, selection.effect, &core::EffectEntry::id)
                : std::vector<core::EffectEntry>::const_iterator{};
            return selected_values && selected_value != selected_values->end() &&
                selected_value->shadow_color != found->shadow_color;
          });
      set_shadow_mixed_color(mixed_light_color);
      enabled_->setEnabled(found->type != core::EffectType::unknown);
      show_component_numeric_mixed(*blur_radius_,sampled,effect_key_addresses("blur_radius"));
      show_component_numeric_mixed(*shadow_x_,sampled,effect_key_addresses("shadow_x"));
      show_component_numeric_mixed(*shadow_y_,sampled,effect_key_addresses("shadow_y"));
      show_component_numeric_mixed(*opacity_,sampled,effect_key_addresses("shadow_opacity"),100.0);
      bool mixed_enabled{};
      for (const auto& address : effect_key_addresses("enabled"))
        if (const auto value=core::animation_base_value(sampled,address.owner,address.property))
          mixed_enabled |= std::get<bool>(*value)!=found->enabled;
      enabled_->setCheckState(mixed_enabled ? Qt::PartiallyChecked : found->enabled ? Qt::Checked : Qt::Unchecked);
      advanced_effect_->setEffect(&*found);
    }
  }
  for (auto* key : effect_keys_) key->refresh();
  enabled_key_->setAvailable(selected.has_value() || effect_selection.has_value());
  opacity_key_->setAvailable(selected.has_value() || light);
  overprint_key_->setAvailable(selected.has_value() && !effect_selection);
  unique_->setEnabled(selected_tag().has_value());
  refreshing_ = false;
  update_inspection_layout();
  (void)row;
}

void Slice005Controls::set_edit_enabled(bool enabled) {
  const std::array<QWidget*, 8> controls{
      enabled_, opacity_, appearance_blend_, blur_radius_, shadow_x_, shadow_y_,
      shadow_color_, overprint_};
  for (auto* control : controls) control->setEnabled(enabled);
  if (!enabled) {
    for (auto* key : effect_keys_) key->setEnabled(false);
    enabled_key_->setAvailable(false); opacity_key_->setAvailable(false);
    overprint_key_->setAvailable(false);
  }
  unique_->setEnabled(false);
}

void Slice005Controls::add_entry(core::AppearanceEntryKind kind) {
  const auto owner = primary_owner();
  if (!owner) return fail(QStringLiteral("Select a drawable first"));
  core::AppearanceTarget target{core::AppearanceOwnerKind::base, *owner};
  if (const auto scope = rasterize_scope()) {
    target = *scope;
  } else if (const auto tag = selected_tag()) {
    if (const auto* style = editor_.session.document().appearance.find_style_tag(*tag))
      target = {core::AppearanceOwnerKind::style_definition, style->definition};
  }
  std::size_t insertion = static_cast<std::size_t>(-1);
  if (const auto current = selected_entry()) {
    target = current->target;
    if (const auto* entries = editor_.session.document().appearance.appearance_entries(target)) {
      const auto found = std::ranges::find(*entries, current->entry,
                                           &core::AppearanceEntry::id);
      if (found != entries->end())
        insertion = static_cast<std::size_t>(found - entries->begin()) + 1;
    }
  }
  const auto part = target.kind == core::AppearanceOwnerKind::base ? part_scope_.value_or(core::AppearancePart::all)
                                                                    : core::AppearancePart::all;
  complete(editor_.appearance.add_appearance_entry(target, kind, insertion, part));
}

void Slice005Controls::setup_part_tabs() {
  part_tabs_ = new AttributeTabs(stack_controls_);
  part_tabs_->setAccessibleName(QStringLiteral("Appearance parts"));
  part_tabs_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  bind_attribute_help(part_tabs_->tabBar(), QStringLiteral("AppearancePartTabs"));
  // The tabs only scope the list below; their pages stay empty.
  for (const auto part : {core::AppearancePart::anchors, core::AppearancePart::handles, core::AppearancePart::lines}) {
    const auto name = QString::fromUtf8(core::appearance_part_name(part).data());
    auto* page = new QWidget(part_tabs_);
    page->setFixedHeight(0);
    const int index = part_tabs_->addTab(page, name.left(1).toUpper() + name.mid(1));
    part_tabs_->setTabToolTip(index, attribute_tooltip(QStringLiteral("AppearancePartTabs.") + name));
  }
  part_tabs_->setVisible(false);
  auto* stack = static_cast<QVBoxLayout*>(stack_controls_->layout());
  stack->insertWidget(stack->indexOf(rows_), part_tabs_);
  connect(part_tabs_, &QTabWidget::currentChanged, this, [this] {
    if (refreshing_) return;
    current_entry_.reset();
    refresh();
  });
}

void Slice005Controls::refresh_part_tabs(const std::optional<core::Uuid>& owner, bool listed_chain) {
  const auto* generate = owner ? editor_.session.document().find_generate_modifier(*owner) : nullptr;
  const bool parts = !listed_chain && generate && core::generate_appearance_parts(generate->kind);
  part_tabs_->setVisible(parts);
  part_scope_.reset();
  if (parts) part_scope_ = static_cast<core::AppearancePart>(part_tabs_->currentIndex() + 1);
}

void Slice005Controls::open_shadow_picker() {
  shadow_picker_owner_.clear();
  for (QWidget* candidate = parentWidget(); candidate; candidate = candidate->parentWidget()) {
    if (candidate->objectName() == QStringLiteral("AppearanceSettingsPopover")) {
      shadow_picker_owner_ = candidate;
      break;
    }
  }
  if (shadow_picker_owner_) shadow_picker_owner_->hide();
  shadow_picker_open_ = true;
  shadow_picker().showBelow(
      *shadow_color_, shadow_color_->color(),
      {[this] { return begin_shadow_color_edit(); },
       [this](core::Color color) { preview_shadow_color(color); },
       [this] { commit_shadow_color_edit(); restore_shadow_picker_owner(); },
       [this] { cancel_shadow_color_edit(); restore_shadow_picker_owner(); },
       [this] { begin_shadow_exposure(); },
       [this](double stops) { return preview_shadow_exposure(stops); }},
      QStringLiteral("Effect Color"), true);
  if (!shadow_picker_->isVisible()) restore_shadow_picker_owner();
}

void Slice005Controls::restore_shadow_picker_owner() {
  if (!shadow_picker_open_) return;
  shadow_picker_open_ = false;
  const QPointer<QWidget> owner = shadow_picker_owner_;
  shadow_picker_owner_.clear();
  if (owner) QTimer::singleShot(0, owner, [owner] {
    if (owner) { owner->show(); owner->raise(); }
  });
}

bool Slice005Controls::begin_shadow_color_edit() {
  if (shadow_edit_ || editor_.session.transaction_active()) return false;
  color_effects_ = selected_effects(true);
  if (color_effects_.empty()) return false;
  if (!shadow_edit_.begin("Set Effect Color")) { color_effects_.clear(); return false; }
  return true;
}

void Slice005Controls::preview_shadow_color(core::Color color, bool rgb_only) {
  if (!shadow_edit_ || color_effects_.empty()) return;
  core::EffectProperties properties;
  properties.shadow_color = color;
  if (!shadow_edit_.check(editor_.effects.set_effect_properties(color_effects_, properties,"Set Effect Color",rgb_only)))
    return;
  refresh_shadow_color();
  previewed_();
}

void Slice005Controls::commit_shadow_color_edit() {
  shadow_edit_.commit([this](const core::ActionResult& result) {
    if (result.ok && shadow_picker_) shadow_picker_->rememberColor(shadow_color_->color());
    complete(result);
  });
}

void Slice005Controls::cancel_shadow_color_edit() { shadow_edit_.cancel(); }

void Slice005Controls::finish_parameter_gesture() {
  parameter_edit_.commit([this](const core::ActionResult& result) { complete(result); });
}

void Slice005Controls::cancel_parameter_gesture() { parameter_edit_.cancel(); }

bool Slice005Controls::begin_parameter_gesture(const char* label) {
  if (editor_.session.transaction_active()) return true;
  parameter_edit_.release();
  return parameter_edit_.begin(label);
}

void Slice005Controls::edit_selected_effect(const core::EffectProperties& properties) {
  const bool shadow_only = properties.shadow_offset || properties.shadow_offset_x || properties.shadow_offset_y || properties.shadow_color ||
      properties.shadow_opacity;
  const auto selected = selected_effects(shadow_only, !properties.blur_radius.has_value());
  if (selected.empty()) return;
  complete(editor_.effects.set_effect_properties(selected, properties));
}

void Slice005Controls::stream_selected_effect(const core::EffectProperties& properties) {
  const bool shadow_only = properties.shadow_offset || properties.shadow_offset_x || properties.shadow_offset_y || properties.shadow_color ||
      properties.shadow_opacity;
  auto selected = gesture_effects_.empty() ? selected_effects(shadow_only, !properties.blur_radius.has_value())
                                           : gesture_effects_;
  if (selected.empty()) return;
  const bool opens = !editor_.session.transaction_active();
  if (!begin_parameter_gesture("Effect Parameter Gesture")) return;
  if (opens) gesture_effects_ = selected;
  if (parameter_edit_.check(editor_.effects.set_effect_properties(selected, properties))) previewed_();
}

void Slice005Controls::complete(const core::ActionResult& result) {
  if (!result.ok) return fail(QString::fromStdString(result.message));
  const auto generation = editor_.session.document().mutation_revision();
  changed_(); refresh();
  QTimer::singleShot(500, this, [this, generation] {
    if (editor_.session.document().mutation_revision() != generation) return;
    const auto refined = editor_.evaluation.request_evaluation_quality(
        core::EvaluationQuality::final, generation);
    if (refined.ok) { changed_(); refresh(); }
  });
}

void Slice005Controls::fail(QString message) { failed_(std::move(message)); }

void Slice005Controls::cancelled(const core::ActionResult& result) {
  if (!result.ok) fail(QString::fromStdString(result.message));
  changed_(); refresh();
}

}  // namespace vecto::ui::windows
