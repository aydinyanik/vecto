#include "slice001_controls.hpp"
#include "drawing_show_controls.hpp"
#include "guide_role_control.hpp"  // GAME-034
#include "draw_order_controls.hpp"  // GAME-035
#include "vecto/core/color_commands.hpp"
#include "vecto/core/hierarchy_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/spatial.hpp"

namespace vecto::ui::windows {

Slice001Controls::Slice001Controls(core::EditorServices& editor, std::function<void()> changed,
                 std::function<void(QString)> failed, QWidget* parent)
  : QScrollArea(parent), editor_(editor), changed_(std::move(changed)),
      failed_(std::move(failed)) {
  setObjectName(QStringLiteral("basicAttributes"));
  setAccessibleName(QStringLiteral("Basic Attributes"));
  setFrameShape(QFrame::NoFrame);
  setWidgetResizable(true);

  auto* body = new QWidget;
  auto* body_layout = new QVBoxLayout(body);
  body_layout->setContentsMargins(4, 4, 4, 4);
  body_layout->setSpacing(6);

  auto* general = new QWidget;
  auto* general_layout = new QVBoxLayout(general);
  general_layout->setContentsMargins(2, 2, 2, 2);
  auto* rename_row = new QWidget(general);
  auto* rename_layout = new QHBoxLayout(rename_row);
  rename_layout->setContentsMargins(0, 0, 0, 0);
  rename_ = new QLineEdit(rename_row);
  rename_->setObjectName(QStringLiteral("attributeName"));
  rename_->setPlaceholderText(QStringLiteral("Primary item name"));
  rename_->setAccessibleName(QStringLiteral("Primary item name"));
  rename_layout->addWidget(rename_, 1);
  general_layout->addWidget(rename_row);

  enabled_ = new MixedStateCheckBox(QStringLiteral("Enabled"), general);
  enabled_->setObjectName(QStringLiteral("attributeEnabled"));
  enabled_->setTristate(true);
  enabled_->setAccessibleName(QStringLiteral("Enabled or bypassed state"));
  auto* enabled_row = new QHBoxLayout;
  enabled_key_ = authored_property_key(editor_, std::string(core::kNodeEnabled),
                                       changed_, failed_, enabled_, general);
  enabled_row->addWidget(enabled_key_);
  enabled_row->addWidget(enabled_);
  general_layout->addLayout(enabled_row);

  auto* visibility_row = new QWidget(general);
  auto* visibility_layout = new QHBoxLayout(visibility_row);
  visibility_layout->setContentsMargins(0, 0, 0, 0);
  auto* visibility_label = new QLabel(QStringLiteral("Visibility"), visibility_row);
  visibility_ = new QComboBox(visibility_row);
  visibility_->setObjectName(QStringLiteral("attributeVisibility"));
  visibility_->setAccessibleName(QStringLiteral("Authored visibility"));
  visibility_->addItem(QStringLiteral("Inherit"), static_cast<int>(core::Visibility::inherit));
  visibility_->addItem(QStringLiteral("On"), static_cast<int>(core::Visibility::on));
  visibility_->addItem(QStringLiteral("Off"), static_cast<int>(core::Visibility::off));
  visibility_label->setBuddy(visibility_);
  visibility_key_ = authored_property_key(editor_, std::string(core::kNodeVisibility),
                                          changed_, failed_, visibility_, general);
  visibility_layout->addWidget(visibility_key_);
  visibility_layout->addWidget(visibility_label);
  visibility_layout->addWidget(visibility_, 1);
  general_layout->addWidget(visibility_row);
  visibility_ranges_ = new VisibilityRangeControls(editor_, changed_, failed_, general);
  general_layout->addWidget(visibility_ranges_);
  drawing_show_ = new DrawingShowControls(editor_, changed_, failed_, general);
  general_layout->addWidget(drawing_show_);
  draw_order_ = new DrawOrderControls(editor_, changed_, failed_, general);  // GAME-035
  general_layout->addWidget(draw_order_);
  clip_children_ = new MixedStateCheckBox(QStringLiteral("Clip children"), general);
  clip_children_->setObjectName(QStringLiteral("attributeClipChildren"));
  clip_children_->setAccessibleName(QStringLiteral("Clip children"));
  clip_children_->setToolTip(QStringLiteral("Clip child artwork and effects to this object's curve. Its own appearance is unchanged."));
  clip_key_ = authored_property_key(editor_, std::string(core::kNodeClipChildren),
                                   changed_, failed_, clip_children_, general);
  auto* clip_row = new QHBoxLayout;
  clip_row->addWidget(clip_key_); clip_row->addWidget(clip_children_);
  general_layout->addLayout(clip_row);
  // GAME-034: Guide under Clip children (guide_role_control.hpp).
  guide_ = new GuideRoleControl(editor_, changed_, failed_, clip_key_->sizeHint().width(), general);
  general_layout->addWidget(guide_);
  ignore_clip_row_ = new QWidget(general);
  auto* ignore_layout = new QHBoxLayout(ignore_clip_row_);
  ignore_layout->setContentsMargins(0, 0, 0, 0);
  auto* ignore_label = new QLabel(QStringLiteral("Ignore clip"), ignore_clip_row_);
  ignore_clip_ = new QComboBox(ignore_clip_row_);
  ignore_clip_->setObjectName(QStringLiteral("attributeIgnoreClip"));
  ignore_clip_->setAccessibleName(QStringLiteral("Ignore clip"));
  ignore_clip_->addItem(QStringLiteral("Off"), QStringLiteral("off"));
  ignore_clip_->addItem(QStringLiteral("Immediate Parent"), QStringLiteral("immediate-parent"));
  ignore_clip_->addItem(QStringLiteral("All Ancestors"), QStringLiteral("all-ancestors"));
  ignore_clip_->setToolTip(QStringLiteral("Ignore shape clipping from the immediate parent or all ancestors, for this object and its descendants."));
  ignore_label->setBuddy(ignore_clip_);
  ignore_key_ = authored_property_key(editor_, std::string(core::kNodeIgnoreClip),
                                     changed_, failed_, ignore_clip_, general);
  ignore_layout->addWidget(ignore_key_); ignore_layout->addWidget(ignore_label);
  ignore_layout->addWidget(ignore_clip_, 1);
  general_layout->addWidget(ignore_clip_row_);
  precision_row_ = new QWidget(general);
  auto* precision_layout = new QHBoxLayout(precision_row_);
  precision_layout->setContentsMargins(0, 0, 0, 0);
  auto* precision_label = new QLabel(QStringLiteral("Precision"), precision_row_);
  precision_ = new QComboBox(precision_row_);
  precision_->setObjectName(QStringLiteral("attributePrecision"));
  precision_->setAccessibleName(QStringLiteral("Precision"));
  precision_->addItem(QStringLiteral("Inherit"), QString{});
  for (const auto value : core::kCompositingPrecisions) {
    const auto label = core::compositing_precision_label(value);
    precision_->addItem(QString::fromLatin1(label.data(), static_cast<qsizetype>(label.size())),
                        QString::fromLatin1(core::compositing_precision_name(value).data()));
  }
  precision_label->setBuddy(precision_);
  precision_layout->addWidget(precision_label);
  precision_layout->addWidget(precision_, 1);
  general_layout->addWidget(precision_row_);
  body_layout->addWidget(
      new CollapsibleAttributeSection(QStringLiteral("General"), general, body));

  auto* protection = new QWidget;
  auto* protection_layout = new QVBoxLayout(protection);
  protection_layout->setContentsMargins(2, 2, 2, 2);
  selection_lock_ = lock_check(QStringLiteral("Selection"), core::LockScope::selection,
                               protection);
  transform_lock_ = lock_check(QStringLiteral("Transform"), core::LockScope::transform,
                               protection);
  hierarchy_lock_ = lock_check(QStringLiteral("Hierarchy"), core::LockScope::hierarchy,
                               protection);
  branch_lock_ = lock_check(QStringLiteral("Full Branch"), core::LockScope::full_branch,
                            protection);
  for (auto* lock : {selection_lock_, transform_lock_, hierarchy_lock_, branch_lock_})
    protection_layout->addWidget(lock);
  body_layout->addWidget(
      new CollapsibleAttributeSection(QStringLiteral("Protection"), protection, body));

  body_layout->addStretch(1);
  setWidget(body);

  bind_check_default(enabled_, true);
  bind_combo_default(visibility_, 0); // Ordinary object visibility inherits.
  bind_check_default(clip_children_, false);
  bind_combo_default(ignore_clip_, 0);
  bind_combo_default(precision_, 0); // Inherit
  connect(precision_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    finish(editor_.colors.set_object_precision(editor_.session.selection().ordered,
        core::parse_compositing_precision(precision_->itemData(index).toString().toStdString())));
  });
  connect(clip_children_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (refreshing_ || state == Qt::PartiallyChecked) return;
    finish(editor_.properties.set_properties({{std::string(core::kNodeClipChildren), state == Qt::Checked}}, "Set Clip Children"));
  });
  connect(ignore_clip_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    finish(editor_.properties.set_properties({{std::string(core::kNodeIgnoreClip),
        ignore_clip_->itemData(index).toString().toStdString()}}, "Set Ignore Clip"));
  });
  connect(rename_, &QLineEdit::editingFinished, this, [this] { rename(); });
  connect(enabled_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (refreshing_ || state == Qt::PartiallyChecked) return;
    finish(editor_.properties.set_properties(
        {{std::string(core::kNodeEnabled), state == Qt::Checked}},
        "Set Enabled State"));
  });
  connect(visibility_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    finish(editor_.properties.set_properties({{std::string(core::kNodeVisibility),
        static_cast<core::Visibility>(visibility_->itemData(index).toInt())}},
        "Set Visibility"));
  });
}

void Slice001Controls::refresh() {
  refreshing_ = true;
  const QSignalBlocker rename_block(rename_);
  const QSignalBlocker enabled_block(enabled_);
  const QSignalBlocker visibility_block(visibility_);
  const QSignalBlocker clip_block(clip_children_), ignore_block(ignore_clip_), precision_block(precision_);
  const bool has_selection = !editor_.session.selection().ordered.empty();
  bool mixed_names = false;
  QString common_name;
  if (has_selection) {
    common_name = QString::fromStdString(std::string(
        editor_.session.document().name_of(editor_.session.selection().ordered.front())));
    mixed_names = std::ranges::any_of(editor_.session.selection().ordered,
        [&](const auto& id) {
          return QString::fromStdString(std::string(editor_.session.document().name_of(id))) !=
              common_name;
        });
  }
  if (rename_targets_ != editor_.session.selection().ordered ||
      !rename_->hasFocus() || !rename_->isModified()) {
    rename_->setText(mixed_names ? QString{} : common_name);
    rename_targets_ = editor_.session.selection().ordered;
  }
  rename_->setPlaceholderText(mixed_names ? QStringLiteral("—") : QStringLiteral("Name"));
  rename_->setAccessibleDescription(mixed_names
      ? QStringLiteral("Multiple text values") : QString{});
  rename_->setEnabled(has_selection);
  enabled_key_->refresh();
  visibility_key_->refresh();

  const auto enabled_properties = editor_.properties.common_properties(core::kNodeEnabled);
  const auto* enabled = enabled_properties.empty() ? nullptr : &enabled_properties.front();
  enabled_->setVisible(enabled != nullptr);
  enabled_->setEnabled(enabled != nullptr);
  enabled_->setCheckState(!enabled || enabled->mixed ? Qt::PartiallyChecked :
      std::get<bool>(*enabled->common_value) ? Qt::Checked : Qt::Unchecked);

  const auto visibility_properties = editor_.properties.common_properties(core::kNodeVisibility);
  const auto* visibility = visibility_properties.empty() ? nullptr : &visibility_properties.front();
  visibility_->setEnabled(visibility != nullptr);
  visibility_->setPlaceholderText(visibility && visibility->mixed
      ? QStringLiteral("—") : QString{});
  visibility_->setCurrentIndex(-1);
  if (visibility && !visibility->mixed && visibility->common_value) {
    visibility_->setCurrentIndex(visibility_->findData(static_cast<int>(
        std::get<core::Visibility>(*visibility->common_value))));
  }

  visibility_ranges_->refresh();
  drawing_show_->refresh();
  draw_order_->refresh();  // GAME-035
  clip_key_->refresh(); ignore_key_->refresh();
  const auto clips = editor_.properties.common_properties(core::kNodeClipChildren);
  const auto* clip = clips.empty() ? nullptr : &clips.front();
  clip_children_->setVisible(clip != nullptr);
  clip_children_->setEnabled(clip != nullptr);
  clip_children_->setCheckState(!clip || clip->mixed ? Qt::PartiallyChecked :
      std::get<bool>(*clip->common_value) ? Qt::Checked : Qt::Unchecked);
  guide_->refresh();  // GAME-034
  const auto ignores = editor_.properties.common_properties(core::kNodeIgnoreClip);
  const auto* ignore = ignores.empty() ? nullptr : &ignores.front();
  ignore_clip_row_->setVisible(ignore != nullptr);
  set_combo_choice(*ignore_clip_, ignore);
  // Precision: shared by every selected object, or mixed ("—").
  const auto& document = editor_.session.document();
  const auto& selected = editor_.session.selection().ordered;
  const bool objects = !selected.empty() && std::ranges::all_of(selected, [&](const auto& id) {
    return document.object_of(id) != nullptr;
  });
  precision_row_->setVisible(objects);
  precision_->setEnabled(objects);
  precision_->setCurrentIndex(-1);
  if (objects) {
    const auto first = document.object_of(selected.front())->precision;
    const bool mixed = std::ranges::any_of(selected, [&](const auto& id) {
      return document.object_of(id)->precision != first;
    });
    precision_->setPlaceholderText(mixed ? QStringLiteral("—") : QString{});
    if (!mixed) precision_->setCurrentIndex(first ? precision_->findData(QString::fromLatin1(
        core::compositing_precision_name(*first).data())) : 0);
  }
  refresh_lock(selection_lock_, core::LockScope::selection);
  refresh_lock(transform_lock_, core::LockScope::transform);
  refresh_lock(hierarchy_lock_, core::LockScope::hierarchy);
  refresh_lock(branch_lock_, core::LockScope::full_branch);
  refreshing_ = false;
}

QCheckBox* Slice001Controls::lock_check(QString text, core::LockScope scope, QWidget* parent) {
  auto* result = new MixedStateCheckBox(std::move(text), parent);
  result->setObjectName(scope == core::LockScope::selection
      ? QStringLiteral("attributeSelectionLock")
      : scope == core::LockScope::transform
          ? QStringLiteral("attributeTransformLock")
          : scope == core::LockScope::hierarchy
              ? QStringLiteral("attributeHierarchyLock")
              : QStringLiteral("attributeBranchLock"));
  result->setTristate(true);
  bind_check_default(result, false);
  connect(result, &QCheckBox::checkStateChanged, this,
          [this, result, scope](Qt::CheckState state) {
    if (refreshing_ || state == Qt::PartiallyChecked ||
        editor_.session.inspected_selection().ordered.empty()) return;
    finish(editor_.hierarchy.set_selection_lock(scope, state == Qt::Checked));
  });
  return result;
}

void Slice001Controls::refresh_lock(QCheckBox* check, core::LockScope scope) {
  bool any{};
  bool all = !editor_.session.inspected_selection().ordered.empty();
  for (const auto& id : editor_.session.inspected_selection().ordered) {
    const bool value = editor_.session.document().locks_of(id).value_or(core::LockScopes{})
                           .contains(scope);
    any |= value;
    all &= value;
  }
  const QSignalBlocker blocker(check);
  check->setEnabled(!editor_.session.inspected_selection().ordered.empty());
  check->setCheckState(any != all ? Qt::PartiallyChecked :
                       all ? Qt::Checked : Qt::Unchecked);
}

void Slice001Controls::rename() {
  if (refreshing_ || !rename_->isModified()) return;
  if (rename_targets_ != editor_.session.selection().ordered) { refresh(); return; }
  rename_->setModified(false);
  if (rename_->text().trimmed().isEmpty()) { refresh(); return; }
  finish(editor_.hierarchy.rename_selection(rename_->text().trimmed().toStdString()));
}

void Slice001Controls::finish(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

TransformAttributesControls::TransformAttributesControls(core::EditorServices& editor, std::function<void()> changed,
                            std::function<void()> preview,
                            std::function<void(QString)> failed,
                            QWidget* parent)
  : QScrollArea(parent), editor_(editor), changed_(std::move(changed)),
      preview_(std::move(preview)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("transformAttributes"));
  setAccessibleName(QStringLiteral("Transform Attributes"));
  setFrameShape(QFrame::NoFrame);
  setWidgetResizable(true);
  auto* body = new QWidget;
  auto* layout = new QVBoxLayout(body);
  layout->setContentsMargins(4, 4, 4, 4);

  fixed_ = new QLabel(QStringLiteral("A Motion Tracker follows its footage; its transform is fixed."), body);
  fixed_->setObjectName(QStringLiteral("transformFixed"));
  fixed_->setWordWrap(true); fixed_->setContentsMargins(4, 2, 4, 4); fixed_->hide();
  layout->addWidget(fixed_);
  auto* coordinates = new QWidget;
  auto* coordinate_layout = new QVBoxLayout(coordinates);
  coordinate_layout->setContentsMargins(2, 2, 2, 2);
  spatial_enabled_ = new MixedStateCheckBox(QStringLiteral("3D Card / Group"), coordinates);
  spatial_enabled_->setObjectName(QStringLiteral("SpatialEnabled"));
  spatial_enabled_->setAccessibleName(QStringLiteral("Enable 3D"));
  bind_check_default(spatial_enabled_, false);
  spatial_key_ = authored_property_key(editor_, std::string(core::kSpatialEnabled),
      changed_, failed_, spatial_enabled_, spatial_enabled_);
  coordinate_layout->addWidget(spatial_enabled_);
  connect(spatial_enabled_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (refreshing_ || state == Qt::PartiallyChecked) return;
    finish(editor_.properties.set_properties({{std::string(core::kSpatialEnabled), state == Qt::Checked}}, "Set 3D"));
  });
  add_number(coordinate_layout, QStringLiteral("Position X"), core::kTransformPositionX, 0.0);
  add_number(coordinate_layout, QStringLiteral("Position Y"), core::kTransformPositionY, 0.0);
  add_number(coordinate_layout, QStringLiteral("Rotation Z"), core::kTransformRotation, 0.0);
  add_number(coordinate_layout, QStringLiteral("Scale X"), core::kTransformScaleX, 1.0);
  add_number(coordinate_layout, QStringLiteral("Scale Y"), core::kTransformScaleY, 1.0);
  add_number(coordinate_layout, QStringLiteral("Origin X"), core::kTransformOriginX, 0.0);
  add_number(coordinate_layout, QStringLiteral("Origin Y"), core::kTransformOriginY, 0.0);
  for (const auto& spec : core::kSpatialNumbers)
    add_number(coordinate_layout, QString::fromUtf8(spec.label.data(), spec.label.size()), spec.id, spec.initial);
  pair_property_rows(coordinate_layout, fields_[0].control, fields_[1].control, fields_[7].control);
  pair_property_rows(coordinate_layout, fields_[8].control, fields_[9].control, fields_[2].control);
  pair_property_rows(coordinate_layout, fields_[3].control, fields_[4].control, fields_[10].control);
  pair_property_rows(coordinate_layout, fields_[5].control, fields_[6].control, fields_[11].control);
  // Fields are created in catalog order but shown in X/Y/Z rows; Tab follows the rows.
  QWidget::setTabOrder({spatial_enabled_,
      fields_[0].control->editor(), fields_[1].control->editor(), fields_[7].control->editor(),
      fields_[8].control->editor(), fields_[9].control->editor(), fields_[2].control->editor(),
      fields_[3].control->editor(), fields_[4].control->editor(), fields_[10].control->editor(),
      fields_[5].control->editor(), fields_[6].control->editor(), fields_[11].control->editor()});
  coordinate_count_ = fields_.size();
  for (std::size_t i = 0; i < coordinate_count_; ++i) {
    const auto full = fields_[i].control->editor()->fieldLabel();
    coordinate_labels_.emplace_back(full, short_coordinate_label(full));
  }
  layout->addWidget(new CollapsibleAttributeSection(
      QStringLiteral("Coordinates"), coordinates, body));

  auto* prefixes = new QWidget(body);
  prefix_layout_ = new QVBoxLayout(prefixes);
  prefix_layout_->setContentsMargins(2, 2, 2, 2);
  layout->addWidget(prefixes);
  layout->addStretch(1);
  setWidget(body);
  body->installEventFilter(this);
}

void TransformAttributesControls::refresh(bool position_tangent_preview) {
  // Only the captured position-key tangent stream may retain the other fields.
  // It cannot change their samples, eligibility, prefix schema or key feedback.
  // Still query both position channels through the normal multi-edit sampler.
  const bool reuse_animation_feedback = position_tangent_preview &&
      animation_feedback_ready_ && animation_feedback_selection_ == editor_.session.inspected_selection().ordered &&
      animation_feedback_frame_ == editor_.timeline.current_frame();
  static constexpr std::string_view transform_properties[]{"transform.", core::kSpatialEnabled};
  static constexpr std::string_view position_properties[]{core::kTransformPositionX,
                                                        core::kTransformPositionY};
  const auto descriptors = editor_.properties.common_properties({}, reuse_animation_feedback
      ? std::span<const std::string_view>{position_properties}
      : std::span<const std::string_view>{transform_properties});
  refreshing_ = true;
  bool spatial_coordinates_enabled = true;
  // A Motion Tracker's transform is fixed: shown (identity), never editable or keyable.
  const bool fixed = std::ranges::any_of(editor_.session.inspected_selection().ordered,
      [&](const auto& id) { return editor_.session.document().motion_tracking.find(id) != nullptr; });
  fixed_->setVisible(fixed);
  spatial_enabled_->setEnabled(!fixed);
  if (!reuse_animation_feedback) {
    const auto& displayed = editor_.session.displayed_document();
    spatial_coordinates_enabled = std::ranges::all_of(editor_.session.inspected_selection().ordered,
        [&](const auto& id) {
          return !core::spatial_eligible(displayed, id) || core::camera_of(displayed, id) ||
              core::spatial_inherited(displayed, id);
        });
    const QSignalBlocker block(spatial_enabled_);
    const auto spatial = std::ranges::find(descriptors, core::kSpatialEnabled, &core::PropertyDescriptor::id);
    spatial_enabled_->setVisible(spatial != descriptors.end());
    spatial_enabled_->setCheckState(spatial == descriptors.end() || spatial->mixed ? Qt::PartiallyChecked :
        std::get<bool>(*spatial->common_value) ? Qt::Checked : Qt::Unchecked);
    spatial_key_->refresh();
  }
  if (!reuse_animation_feedback) {
    std::vector<const core::PropertyDescriptor*> prefixes;
    for (const auto& descriptor : descriptors)
      if (descriptor.id.starts_with(core::kTransformPrefix)) prefixes.push_back(&descriptor);
    bool same_schema = fields_.size() == coordinate_count_ + prefixes.size();
    for (std::size_t i = 0; same_schema && i < prefixes.size(); ++i)
      same_schema = fields_[coordinate_count_ + i].id == prefixes[i]->id;
    if (!same_schema) {
      auto* previous = prefix_layout_->parentWidget();
      auto* body = new QWidget(widget());
      delete widget()->layout()->replaceWidget(previous, body);
      previous->hide(); previous->deleteLater();
      prefix_layout_ = new QVBoxLayout(body);
      prefix_layout_->setContentsMargins(2, 2, 2, 2);
      fields_.resize(coordinate_count_);
      for (const auto* descriptor : prefixes) {
        add_number(prefix_layout_, QString::fromStdString(descriptor->label),
            descriptor->id, core::transform_prefix_default(descriptor->id).value_or(0.0));
        if (descriptor->id.ends_with(".position.y") || descriptor->id.ends_with(".scale.y") ||
            descriptor->id.ends_with(".origin.y"))
          pair_property_rows(prefix_layout_, fields_[fields_.size() - 2].control, fields_.back().control);
      }
      constrain_property_content(body);
    }
    prefix_layout_->parentWidget()->setVisible(!prefixes.empty());
  }
  for (auto& field : fields_) {
    if (reuse_animation_feedback && field.id != core::kTransformPositionX &&
        field.id != core::kTransformPositionY) continue;
    const auto found = std::ranges::find(descriptors, field.id,
                                         &core::PropertyDescriptor::id);
    const bool available = found != descriptors.end();
    field.control->setVisible(available);
    field.control->setEnabled(available && !fixed &&
        (!core::spatial_number(field.id) || spatial_coordinates_enabled));
    if (field.key && !reuse_animation_feedback) field.key->refresh();
    if (!available) continue;
    auto* editor = field.control->editor();
    if (field.id == core::kTransformPositionX || field.id == core::kTransformPositionY) {
      const bool managed = !editor_.session.inspected_selection().ordered.empty() && std::ranges::all_of(editor_.session.inspected_selection().ordered,
          [&](const auto& id) { return core::layout_managed(editor_.session.displayed_document(), id); });
      // The label (and its short form) as fit_coordinate_labels shows it.
      const QString label = field.id == core::kTransformPositionX ? (managed ? "Layout Offset X" : "Position X")
                                                                  : (managed ? "Layout Offset Y" : "Position Y");
      auto& labels = coordinate_labels_[std::size_t(&field - fields_.data())];
      if (labels.first != label) { labels = {label, short_coordinate_label(label)}; coordinate_labels_signature_ = 0; }
      editor->setToolTip(managed ? "Offset after Layout placement, in the fitted input space. Does not resize or reorder the allocated slot." : "Local position");
    }
    set_numeric_mixed(*editor, found->mixed, found->common_value
        ? std::optional{std::get<double>(*found->common_value)} : std::nullopt);
  }
  if (!reuse_animation_feedback) {
    animation_feedback_selection_ = editor_.session.inspected_selection().ordered;
    animation_feedback_frame_ = editor_.timeline.current_frame();
    animation_feedback_ready_ = true;
  }
  refreshing_ = false;
  fit_coordinate_labels();
}

void TransformAttributesControls::resizeEvent(QResizeEvent* event) {
  QScrollArea::resizeEvent(event);
  fit_coordinate_labels();
}

QString TransformAttributesControls::short_coordinate_label(const QString& full) {
  // "Position X" -> "P.X", "Layout Offset X" -> "LO.X": the initials, then the axis.
  const auto words = full.split(QLatin1Char(' '), Qt::SkipEmptyParts);
  if (words.size() < 2) return full;
  QString result;
  for (qsizetype i = 0; i + 1 < words.size(); ++i) result += words[i].left(1);
  return result + QLatin1Char('.') + words.back();
}

void TransformAttributesControls::fit_coordinate_labels() {
  // A field's minimum is its label, a 64 px text area and its trailing buttons; three full labels with graph
  // buttons are wider than the default inspector (they pushed the third column past its edge). Re-decided only
  // when the viewport's width, the shown fields, their trailing buttons, a solved value's width or the
  // rows' place change.
  auto* coordinates = coordinate_count_ ? fields_[0].control->parentWidget() : nullptr;
  if (!coordinates || !coordinates->layout() || !widget()) return;
  const int left = fields_[0].control->mapTo(widget(), QPoint(0, 0)).x();
  std::size_t signature = std::size_t(viewport()->width()) * 4099 + std::size_t(std::max(0, left));
  for (std::size_t i = 0; i < coordinate_count_; ++i) {
    const auto* line = dynamic_cast<const vecto::ui::NumericLineEdit*>(fields_[i].control->editor()->findChild<QLineEdit*>());
    signature = signature * 131 + (fields_[i].control->isVisibleTo(this) ? 1 : 0) + (line && line->trailingWidget() ? 2 : 0) +
                (line && line->auxiliaryWidget() ? 4 : 0) + 8 * std::size_t(std::max(0, fields_[i].control->editor()->height()));
    signature = signature * 131 + std::size_t(std::max(0, fields_[i].control->editor()->property("minimumTextArea").toInt()));
  }
  if (signature == coordinate_labels_signature_) return;
  coordinate_labels_signature_ = signature;
  // The width a row has in the viewport (its place in the body, as laid out), against the fields' own minimums with
  // the full labels (the layouts' caches may still hold the previous labels' sizes).
  const int available = viewport()->width() - 2 * std::max(0, left);
  bool compact = false;
  for (std::size_t i = 0; i < coordinate_count_; ++i) {
    auto* editor = fields_[i].control->editor();
    if (editor->fieldLabel() != coordinate_labels_[i].first) editor->setFieldLabel(coordinate_labels_[i].first);
  }
  auto* column = coordinates->layout();
  for (int i = 0; i < column->count() && !compact; ++i) {
    auto* row = column->itemAt(i)->layout();
    if (!row) continue;
    int need = 0, shown = 0;
    for (int j = 0; j < row->count(); ++j)
      if (auto* field = row->itemAt(j)->widget(); field && field->isVisibleTo(this)) { need += field->minimumSizeHint().width(); ++shown; }
    compact = shown > 1 && need + row->spacing() * (shown - 1) > available;
  }
  if (!compact) return;
  for (std::size_t i = 0; i < coordinate_count_; ++i) fields_[i].control->editor()->setFieldLabel(coordinate_labels_[i].second);
}

bool TransformAttributesControls::eventFilter(QObject* watched, QEvent* event) {
  // A field's trailing buttons come and go with its graph state (laid out later): the labels follow the layout.
  if (watched == widget() && event->type() == QEvent::LayoutRequest) {
    fit_coordinate_labels();
    return QScrollArea::eventFilter(watched, event);
  }
  const auto found = std::ranges::find_if(fields_,
      [&](const NumberField& field) { return field.control->editor() == watched; });
  if (found == fields_.end()) return QScrollArea::eventFilter(watched, event);
  // Value changes begin the edit. Popup focus restoration alone must not
  // reopen a transaction after its queued field command has completed.
  if (event->type() == QEvent::FocusOut ||
      event->type() == QEvent::MouseButtonRelease) {
    commit();
  } else if (event->type() == QEvent::KeyPress &&
             static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
    cancel();
    return true;
  }
  return QScrollArea::eventFilter(watched, event);
}

void TransformAttributesControls::commit() {
  if (!editor_.session.transaction_active()) return;
  const auto result = editor_.session.commit_transaction();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_();
}

void TransformAttributesControls::cancel() {
  if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
  changed_();
  refresh();
}

void TransformAttributesControls::finish(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

CollapsibleAttributePage::CollapsibleAttributePage(QString title, QWidget* editor, QWidget* parent)
  : CollapsibleAttributePage(std::move(title), [editor](QWidget*) { return editor; }, parent) {}

CollapsibleAttributePage::CollapsibleAttributePage(QString title, const std::function<QWidget*(QWidget*)>& make_editor,
                                                   QWidget* parent)
  : QScrollArea(parent) {
  setWidgetResizable(true);
  setFrameShape(QFrame::NoFrame);
  // Built inside the viewport: setWidget() then skips a restyle of the whole page.
  auto* body = new QWidget(viewport());
  auto* layout = new QVBoxLayout(body);
  layout->setContentsMargins(4, 4, 4, 4);
  auto* section = new CollapsibleAttributeSection(std::move(title), make_editor, body);
  auto* editor = section->content();
  layout->addWidget(section, qobject_cast<QAbstractScrollArea*>(editor) ? 1 : 0);
  if (!qobject_cast<QAbstractScrollArea*>(editor)) {
    layout->setAlignment(Qt::AlignTop);
    layout->setSizeConstraint(QLayout::SetMinimumSize);
  }
  setWidget(body);
}

ObjectPropertiesControls::ObjectPropertiesControls(core::EditorServices& editor, std::function<void()> changed,
                         std::function<void()> preview,
                         std::function<void(QString)> failed,
                         std::function<void(core::Uuid)> pick_blend_spine,
                         std::function<void()> add_rig_chain,
                         QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      preview_(std::move(preview)), failed_(std::move(failed)),
      pick_blend_spine_(std::move(pick_blend_spine)), add_rig_chain_(std::move(add_rig_chain)) {
  setObjectName(QStringLiteral("objectPropertiesAttributes"));
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(0);
  point_ids_ = new PointIdentityControls(editor_, changed_, preview_, failed_, this);
  layout_->addWidget(point_ids_);
}

void ObjectPropertiesControls::refresh(QJsonObject* section_timings,
              bool position_tangent_preview, bool node_tool_active) {
  point_ids_->refresh(node_tool_active);
  // This host exposes rectangle/primitive/Blend/filter-layer intent, never
  // sampled transforms. Tangents preserve its schema and values.
  if (position_tangent_preview && active_) return;
  QElapsedTimer timer;
  if (section_timings) timer.start();
  std::string type = "empty";
  if (editor_.session.inspected_selection().primary) {
    const auto& id = *editor_.session.inspected_selection().primary;
    if (editor_.session.document().find_blend(id)) type = "blend";
    else if (const auto* group = editor_.session.document().find_group(id); group && group->camera)
      type = "camera";
    else if (const auto* group = editor_.session.document().find_group(id); group && group->bone)
      type = "bone";
    else if (const auto* group = editor_.session.document().find_group(id); group && group->filter_layer)
      type = "filter-layer";
    else if (const auto* group = editor_.session.document().find_group(id); group && group->recording)
      type = "recording-overlay";
    else if (const auto* group = editor_.session.document().find_group(id); group && group->perspective)
      type = "perspective/" + std::to_string(static_cast<int>(group->perspective->role));
    else if (const auto* group = editor_.session.document().find_group(id); group && group->pattern)
      type = "pattern";
    else if (const auto* primitive = editor_.session.document().find_primitive(id))
      type = "primitive/" + std::to_string(static_cast<int>(primitive->kind));
    else {
      // Specialized editors own other node types; Groups use an empty page.
      type = "other";
    }
  }
  if (std::ranges::any_of(editor_.session.inspected_selection().ordered, [this](const auto& id) {
        return core::dimension_of(editor_.session.document(), id) != nullptr; })) type = "dimension-selection";
  if (std::ranges::any_of(editor_.session.inspected_selection().ordered, [this](const auto& id) {
        return core::selection_object(editor_.session.document(), id) != nullptr; })) type = "selection-object";
  if (std::ranges::any_of(editor_.session.inspected_selection().ordered, [this](const auto& id) {
        const auto* group = editor_.session.document().find_group(id);
        return group && group->particles_3d; })) type = "particles3d";
  static constexpr std::string_view prefixes[]{
      "particles3d.", "selection.", "primitive.", "blend.", "filter_layer.", "recording.", "perspective.", "camera.", "bone.", "pattern.", "dimension.", core::kNodeEnabled};
  auto schema = type == "other" || type == "empty"
      ? std::vector<core::PropertyDescriptor>{} : editor_.properties.common_properties({}, prefixes);
  std::string key = type;
  for (const auto& property : schema) key += "|" + property.id;
  auto found = std::ranges::find(panels_, key, &CachedPanel::key);
  if (found == panels_.end()) {
    // Bound retained widget memory even for many heterogeneous schemas.
    if (panels_.size() == 32) {
      const auto oldest = std::ranges::min_element(panels_, {}, &CachedPanel::used);
      oldest->panel->hide();
      layout_->removeWidget(oldest->panel);
      if (active_ == oldest->panel) active_ = nullptr;
      oldest->panel->deleteLater();
      panels_.erase(oldest);
    }
    auto* panel = new ObjectTypePropertiesPanel(editor_, changed_, preview_,
        failed_, pick_blend_spine_, add_rig_chain_, schema, this);
    panel->setProperty("objectPanelType", QString::fromStdString(type));
    panel->pick_dimension = [this](auto ids, bool start) { if (pick_dimension) pick_dimension(std::move(ids), start); };
    panel->hide();
    layout_->insertWidget(0, panel);
    panels_.push_back({std::move(key), panel, 0});
    found = panels_.end() - 1;
  }
  found->used = ++clock_;
  if (active_ != found->panel) {
    if (active_) active_->hide();
    active_ = found->panel;
  }
  if (section_timings) {
    section_timings->insert("object_schema", timer.nsecsElapsed() / 1e6);
    timer.restart();
  }
  active_->refresh(schema, section_timings);
  active_->show();
  if (section_timings) section_timings->insert("object_panel", timer.nsecsElapsed() / 1e6);
}

}  // namespace vecto::ui::windows
