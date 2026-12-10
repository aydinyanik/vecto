#include "slice001_controls.hpp"
#include <tuple>
#include "vecto/core/property_commands.hpp"

namespace vecto::ui::windows {

void ObjectTypePropertiesPanel::setup_blend_controls(QWidget* properties, QVBoxLayout* layout) {
  // Rows follow the Artboard inspector: titled groups with short related controls
  // sharing a row. Refresh hides each title together with its rows.
  const auto add_group = [&](const QString& title) {
    auto* group = new AttributeGroupTitle(title, properties);
    layout->addWidget(group);
    return group;
  };
  // A labeled dropdown row; refresh toggles the row through the combo's parent.
  const auto add_combo_row = [&](const QString& label, QComboBox*& combo,
                                 const QString& object_name, const QString& accessible) {
    auto* row = new QWidget(properties);
    auto* row_layout = new QHBoxLayout(row);
    row_layout->setContentsMargins(0, 0, 0, 0);
    auto* text = new QLabel(label, row);
    row_layout->addWidget(text);
    combo = new QComboBox(row);
    combo->setObjectName(object_name);
    combo->setAccessibleName(accessible);
    combo->setPlaceholderText(QStringLiteral("—"));
    text->setBuddy(combo);
    row_layout->addWidget(combo, 1);
    layout->addWidget(row);
    return row;
  };
  const auto commit_choice = [this](QComboBox* combo, std::string_view id, const char* undo) {
    connect(combo, &QComboBox::currentIndexChanged, this,
            [this, combo, property = std::string(id), undo = std::string(undo)](int index) {
      if (refreshing_ || index < 0) return;
      const auto result = editor_.properties.set_properties(
          {{property, combo->itemData(index).toString().toStdString()}}, undo);
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else changed_();
    });
  };
  const auto add_toggle = [&](const QString& label, std::string_view id, bool initial,
                              MixedStateCheckBox*& output, AnimationKeyButton*& key) {
    output = new MixedStateCheckBox(label, properties);
    output->setObjectName(QStringLiteral("Object_") +
                          QString::fromStdString(std::string(id)));
    output->setTristate(true);
    layout->addWidget(output);
    connect(output, &QCheckBox::checkStateChanged, this,
            [this, property = std::string(id)](Qt::CheckState state) {
      if (refreshing_ || state == Qt::PartiallyChecked) return;
      const auto result = editor_.properties.set_properties(
          {{property, state == Qt::Checked}}, "Set Blend Property");
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else changed_();
    });
    key = authored_property_key(editor_, std::string(id), changed_, failed_, output, output);
    bind_check_default(output, initial);
    return output;
  };
  // Shape Spline and Color Spline share one Linear/Cubic/Akima/Monotone row layout.
  const auto add_spline_row = [&](std::string_view id, const QString& label, const QString& accessible,
                                  const char* undo, core::BlendSpline initial,
                                  QComboBox*& combo, AnimationKeyButton*& key) {
    auto* row = add_combo_row(label, combo,
        QStringLiteral("Object_") + QString::fromUtf8(id.data(), static_cast<int>(id.size())), accessible);
    for (std::size_t index = 0; index < core::kBlendSplineNames.size(); ++index)
      combo->addItem(QString::fromUtf8(core::kBlendSplineLabels[index]),
                     QString::fromUtf8(core::kBlendSplineNames[index]));
    bind_combo_default(combo, static_cast<int>(initial));
    key = authored_property_key(editor_, std::string(id), changed_, failed_, combo, combo);
    commit_choice(combo, id, undo);
    return row;
  };
  const auto number_row = [this](std::string_view id) -> QWidget* {
    const auto found = std::ranges::find(fields_, id, &NumberField::id);
    return found == fields_.end() ? nullptr : found->control;
  };
  const core::BlendIntent defaults;

  // Blend: state, effects and step spacing.
  blend_group_titles_.push_back(add_group(QStringLiteral("Blend")));
  auto* enabled = add_toggle(QStringLiteral("Enabled"), core::kNodeEnabled,
                             defaults.enabled, blend_enabled_, blend_enabled_key_);
  auto* combine = add_toggle(QStringLiteral("Combine Effects"), core::kBlendCombineEffects,
                             defaults.combine_effects, blend_combine_effects_,
                             blend_combine_effects_key_);
  pair_property_rows(layout, enabled, combine);
  add_combo_row(QStringLiteral("Spacing"), blend_spacing_,
                QStringLiteral("Object_blend.spacing_mode"), QStringLiteral("Blend spacing mode"));
  blend_spacing_->addItem(QStringLiteral("Smooth Blend"),
                          QStringLiteral("smooth-color"));
  blend_spacing_->addItem(QStringLiteral("Specified Distance"),
                          QStringLiteral("specified-distance"));
  blend_spacing_->addItem(QStringLiteral("Specified Steps"),
                          QStringLiteral("specified-steps"));
  bind_combo_default(blend_spacing_, static_cast<int>(defaults.spacing_mode));
  blend_spacing_key_ = authored_property_key(editor_, std::string(core::kBlendSpacingMode),
      changed_, failed_, blend_spacing_, blend_spacing_);
  commit_choice(blend_spacing_, core::kBlendSpacingMode, "Change Blend Spacing");
  add_number(layout, QStringLiteral("Specified Steps"),
             core::kBlendIntermediateCount, 3.0, 0.0, true);
  add_number(layout, QStringLiteral("Specified Distance"),
             core::kBlendDistance, 20.0, 0.000001);

  // Interpolation: shape/color splines and the color space.
  blend_interpolation_title_ = add_group(QStringLiteral("Interpolation"));
  auto* shape_spline = add_spline_row(core::kBlendShapeSpline, QStringLiteral("Shape Spline"),
      QStringLiteral("Blend shape spline"), "Change Blend Shape Spline",
      defaults.shape_spline, blend_shape_spline_, blend_shape_spline_key_);
  auto* color_spline = add_spline_row(core::kBlendColorSpline, QStringLiteral("Color Spline"),
      QStringLiteral("Blend color spline"), "Change Blend Color Spline",
      defaults.color_spline, blend_color_spline_, blend_color_spline_key_);
  pair_property_rows(layout, shape_spline, color_spline);
  auto* color_row = add_combo_row(QStringLiteral("Color interpolation"), blend_color_space_,
      QStringLiteral("Object_blend.color_space"), QStringLiteral("Blend color interpolation"));
  for (std::size_t index = 0; index < core::kBlendColorSpaceNames.size(); ++index)
    blend_color_space_->addItem(QString::fromUtf8(core::kBlendColorSpaceLabels[index]),
        QString::fromUtf8(core::kBlendColorSpaceNames[index]));
  blend_color_space_->setToolTip(QStringLiteral(
      "Color space used between source colors and gradient stops. OKLCH and CIELCH "
      "follow the selected hue route; neutral colors borrow the other source's hue."));
  bind_combo_default(blend_color_space_, static_cast<int>(defaults.color_space));
  blend_color_space_key_ = authored_property_key(editor_, std::string(core::kBlendColorSpace),
      changed_, failed_, blend_color_space_, blend_color_space_);
  commit_choice(blend_color_space_, core::kBlendColorSpace, "Change Blend Color Interpolation");
  blend_longest_hue_route_ = new MixedStateCheckBox(QStringLiteral("Longest hue route"), color_row);
  blend_longest_hue_route_->setObjectName(QStringLiteral("Object_blend.longest_hue_route"));
  blend_longest_hue_route_->setAccessibleName(QStringLiteral("Blend longest hue route"));
  blend_longest_hue_route_->setTristate(true);
  blend_longest_hue_route_->setToolTip(QStringLiteral(
      "Travel the long way around the color wheel in OKLCH or CIELCH. "
      "Off uses the shortest route. Other color spaces are unaffected."));
  bind_check_default(blend_longest_hue_route_, defaults.longest_hue_route);
  blend_longest_hue_route_key_ = authored_property_key(editor_, std::string(core::kBlendLongestHueRoute),
      changed_, failed_, blend_longest_hue_route_, blend_longest_hue_route_);
  color_row->layout()->addWidget(blend_longest_hue_route_);
  connect(blend_longest_hue_route_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (refreshing_ || state == Qt::PartiallyChecked) return;
    const auto result = editor_.properties.set_properties(
        {{std::string(core::kBlendLongestHueRoute), state == Qt::Checked}}, "Change Blend Hue Route");
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else changed_();
  });

  // Path: replacement spine, step alignment and spine direction.
  blend_group_titles_.push_back(add_group(QStringLiteral("Path")));
  blend_spine_row_ = new QWidget(properties);
  auto* spine_layout = new QHBoxLayout(blend_spine_row_);
  spine_layout->setContentsMargins(0, 0, 0, 0);
  spine_layout->addWidget(
      new QLabel(QStringLiteral("Spine"), blend_spine_row_));
  blend_spine_ = make_object_reference_picker(editor_, blend_spine_row_, "Object_blend.spine", "Blend replacement spine",
      [this](std::optional<core::Uuid> reference) {
    if (refreshing_) return;
    const auto result = editor_.properties.set_properties(
        {{std::string(core::kBlendSpine), reference ? reference->text() : std::string{}}},
        "Set Blend Spine");
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else changed_();
  });
  spine_layout->addWidget(blend_spine_, 1);
  layout->addWidget(blend_spine_row_);
  auto* align_row = add_combo_row(QStringLiteral("Alignment"), blend_align_,
      QStringLiteral("Object_blend.align"), QStringLiteral("Blend alignment"));
  blend_align_->setToolTip(QStringLiteral(
      "Page keeps every blended shape in page orientation. Path rotates each "
      "shape to follow the replacement spine tangent. Without a spine, retained "
      "Path keys display and evaluate as Page until a spine is restored."));
  blend_align_->addItem(QStringLiteral("Page"), QStringLiteral("page"));
  blend_align_->addItem(QStringLiteral("Path"), QStringLiteral("path"));
  bind_combo_default(blend_align_, static_cast<int>(defaults.align));
  blend_align_key_ = authored_property_key(editor_, std::string(core::kBlendAlign),
      changed_, failed_, blend_align_, blend_align_);
  commit_choice(blend_align_, core::kBlendAlign, "Change Blend Alignment");
  auto* reverse_spine = add_toggle(QStringLiteral("Reverse Spine"), core::kBlendReverseSpine,
                                   defaults.reverse_spine, blend_reverse_spine_,
                                   blend_reverse_spine_key_);
  pair_property_rows(layout, align_row, reverse_spine);
  add_number(layout, QStringLiteral("Start"), core::kBlendRangeStart, defaults.range_start, 0.0);
  add_number(layout, QStringLiteral("End"), core::kBlendRangeEnd, defaults.range_end, 0.0);
  pair_property_rows(layout, number_row(core::kBlendRangeStart), number_row(core::kBlendRangeEnd));
  add_number(layout, QStringLiteral("Offset"), core::kBlendRangeOffset, defaults.range_offset,
             -core::kBlendRangeOffsetLimit);
  auto* range_wrap = add_toggle(QStringLiteral("Wrap Around"), core::kBlendRangeWrap,
                                defaults.range_wrap, blend_range_wrap_, blend_range_wrap_key_);
  pair_property_rows(layout, number_row(core::kBlendRangeOffset), range_wrap);
  add_toggle(QStringLiteral("Map to Full Range"), core::kBlendRangeMapFull,
             defaults.range_map_full, blend_range_map_full_, blend_range_map_full_key_);

  // Stacking: step draw order and front-to-back direction.
  blend_group_titles_.push_back(add_group(QStringLiteral("Stacking")));
  auto* order_row = add_combo_row(QStringLiteral("Draw Order"), blend_draw_order_,
      QStringLiteral("Object_blend.draw_order"), QStringLiteral("Blend draw order"));
  for (std::size_t index = 0; index < core::kGeneratedDrawOrders.size(); ++index)
    blend_draw_order_->addItem(QString::fromUtf8(core::kGeneratedDrawOrderLabels[index]),
                               QString::fromUtf8(core::kGeneratedDrawOrders[index]));
  bind_combo_default(blend_draw_order_, static_cast<int>(defaults.draw_order));
  blend_draw_order_key_ = authored_property_key(editor_, std::string(core::kBlendDrawOrder),
      changed_, failed_, blend_draw_order_, blend_draw_order_);
  commit_choice(blend_draw_order_, core::kBlendDrawOrder, "Change Blend Draw Order");
  add_number(layout, QStringLiteral("Order Seed"), core::kBlendDrawOrderSeed, 0.0, 0.0, true);
  pair_property_rows(layout, order_row, number_row(core::kBlendDrawOrderSeed));
  add_toggle(QStringLiteral("Reverse Front-to-Back"), core::kBlendReverseStacking,
             defaults.reverse_stacking, blend_reverse_stacking_, blend_reverse_stacking_key_);

  // Sources: per-source path direction.
  blend_group_titles_.push_back(add_group(QStringLiteral("Sources")));
  auto* reverse_a = add_toggle(QStringLiteral("Reverse Source A"), core::kBlendReverseA,
                               defaults.reverse_a, blend_reverse_a_, blend_reverse_a_key_);
  auto* reverse_b = add_toggle(QStringLiteral("Reverse Source B"), core::kBlendReverseB,
                               defaults.reverse_b, blend_reverse_b_, blend_reverse_b_key_);
  pair_property_rows(layout, reverse_a, reverse_b);
}

std::size_t ObjectTypePropertiesPanel::refresh_blend_controls(
    const std::vector<core::PropertyDescriptor>& descriptors,
    bool blend_selected) {
  const auto spacing = std::ranges::find(
      descriptors, core::kBlendSpacingMode, &core::PropertyDescriptor::id);
  blend_spacing_->parentWidget()->setVisible(blend_selected && spacing != descriptors.end());
  for (auto* title : blend_group_titles_) title->setVisible(blend_selected);
  std::size_t visible{};
  if (blend_selected && spacing != descriptors.end()) {
    blend_spacing_->setCurrentIndex(spacing->mixed || !spacing->common_value ? -1 :
        blend_spacing_->findData(QString::fromStdString(
            std::get<std::string>(*spacing->common_value))));
    ++visible;
  }
  blend_align_->parentWidget()->setVisible(blend_selected);
  const auto color_space = std::ranges::find(
      descriptors, core::kBlendColorSpace, &core::PropertyDescriptor::id);
  blend_color_space_->parentWidget()->setVisible(color_space != descriptors.end());
  blend_interpolation_title_->setVisible(blend_selected || color_space != descriptors.end());
  if (color_space != descriptors.end()) {
    blend_color_space_->setCurrentIndex(color_space->mixed || !color_space->common_value ? -1 :
        blend_color_space_->findData(QString::fromStdString(std::get<std::string>(*color_space->common_value))));
    ++visible;
  }
  for (const auto& [id, combo, key] : {
           std::tuple{core::kBlendShapeSpline, blend_shape_spline_, blend_shape_spline_key_},
           std::tuple{core::kBlendColorSpline, blend_color_spline_, blend_color_spline_key_}}) {
    const auto spline = std::ranges::find(descriptors, id, &core::PropertyDescriptor::id);
    combo->parentWidget()->setVisible(blend_selected && spline != descriptors.end());
    if (blend_selected && spline != descriptors.end()) {
      combo->setCurrentIndex(spline->mixed || !spline->common_value ? -1 :
          combo->findData(QString::fromStdString(std::get<std::string>(*spline->common_value))));
      ++visible;
    }
    if (key) key->refresh();
  }
  blend_spine_row_->setVisible(blend_selected);
  const auto order = std::ranges::find(descriptors, core::kBlendDrawOrder, &core::PropertyDescriptor::id);
  blend_draw_order_->parentWidget()->setVisible(blend_selected && order != descriptors.end());
  if (blend_selected && order != descriptors.end()) {
    blend_draw_order_->setCurrentIndex(order->mixed || !order->common_value ? -1 :
        blend_draw_order_->findData(QString::fromStdString(std::get<std::string>(*order->common_value))));
    ++visible;
  }
  if (blend_draw_order_key_) blend_draw_order_key_->refresh();
  if (!blend_selected) return visible;
  const bool path_available = std::ranges::none_of(editor_.session.inspected_selection().ordered,
      [&](const core::Uuid& id) {
        const auto* blend = editor_.session.document().find_blend(id);
        return blend && !blend->spine;
      });
  blend_align_->setItemData(
      1, path_available ? QVariant{} : QVariant{0}, Qt::UserRole - 1);
  const auto alignment = std::ranges::find(
      descriptors, core::kBlendAlign, &core::PropertyDescriptor::id);
  blend_align_->setCurrentIndex(alignment == descriptors.end() || alignment->mixed ||
      !alignment->common_value ? -1 : blend_align_->findData(QString::fromStdString(
          std::get<std::string>(*alignment->common_value))));
  const auto spine = std::ranges::find(descriptors, core::kBlendSpine, &core::PropertyDescriptor::id);
  const auto* reference = spine != descriptors.end() && spine->common_value
      ? std::get_if<std::string>(&*spine->common_value) : nullptr;
  blend_spine_->setReference(reference && !reference->empty() ? std::optional{core::Uuid{*reference}} : std::nullopt);
  blend_spine_->setMixed(spine == descriptors.end() || spine->mixed);
  return visible + 2;
}

void ObjectTypePropertiesPanel::setup_grid_controls(QWidget* properties, QVBoxLayout* layout) {
  const auto pair_row = [](QVBoxLayout* column) {
    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    column->addLayout(row);
    return row;
  };
  // Size heads the shared Width/Height rows the constructor already added.
  const auto number_row = [this](std::string_view id) -> QWidget* {
    const auto found = std::ranges::find(fields_, id, &NumberField::id);
    return found == fields_.end() ? nullptr : found->control;
  };
  auto* width = number_row(core::kPrimitiveWidth);
  auto* height = number_row(core::kPrimitiveHeight);
  if (width && height && layout->indexOf(width) >= 0 && layout->indexOf(height) >= 0) {
    layout->insertWidget(layout->indexOf(width), new AttributeGroupTitle(QStringLiteral("Size"), properties));
    pair_property_rows(layout, width, height);
  }
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Grid"), properties));
  grid_spacing_mode_ = new QComboBox(properties);
  grid_spacing_mode_->setObjectName(QStringLiteral("Object_primitive.grid.spacing_mode"));
  grid_spacing_mode_->setAccessibleName(QStringLiteral("Grid spacing mode"));
  grid_spacing_mode_->addItem(QStringLiteral("Per Step"), QStringLiteral("per-step"));
  grid_spacing_mode_->addItem(QStringLiteral("End Point"), QStringLiteral("end-point"));
  layout->addWidget(grid_spacing_mode_);
  bind_combo_default(grid_spacing_mode_, grid_spacing_mode_->findData(QString::fromStdString(
      std::string(core::grid_spacing_mode_name(core::PrimitiveIntent{}.grid_spacing_mode)))));
  grid_keys_.push_back(authored_property_key(editor_, std::string(core::kPrimitiveGridSpacingMode),
      changed_, failed_, grid_spacing_mode_, grid_spacing_mode_));
  connect(grid_spacing_mode_, &QComboBox::currentIndexChanged, this,
          [this](int index) {
    if (refreshing_ || index < 0) return;
    const auto result = editor_.properties.set_properties(
        {{std::string(core::kPrimitiveGridSpacingMode),
          grid_spacing_mode_->itemData(index).toString().toStdString()}},
        "Change Grid Spacing Mode");
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else changed_();
  });
  auto* segments = pair_row(layout);
  add_number(segments, QStringLiteral("Segments X"),
             core::kPrimitiveGridXSegments, 4.0, 0.0, true);
  add_number(segments, QStringLiteral("Y"),
             core::kPrimitiveGridYSegments, 4.0, 0.0, true);
  auto* spacing = pair_row(layout);
  add_number(spacing, QStringLiteral("Spacing X"),
             core::kPrimitiveGridSpacingX, 40.0, 0.01);
  add_number(spacing, QStringLiteral("Y"),
             core::kPrimitiveGridSpacingY, 40.0, 0.01);
  const auto add_toggle = [this, properties, layout](
      QString label, std::string_view id, MixedStateCheckBox*& output) {
    output = new MixedStateCheckBox(std::move(label), properties);
    output->setObjectName(QStringLiteral("Object_") +
                          QString::fromStdString(std::string(id)));
    output->setTristate(true);
    grid_keys_.push_back(authored_property_key(editor_, std::string(id),
        changed_, failed_, output, output));
    layout->addWidget(output);
    connect(output, &QCheckBox::checkStateChanged, this,
            [this, property = std::string(id)](Qt::CheckState state) {
      if (refreshing_ || state == Qt::PartiallyChecked) return;
      const auto result = editor_.properties.set_properties(
          {{property, state == Qt::Checked}}, "Set Grid Property");
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else changed_();
    });
  };
  add_toggle(QStringLiteral("Link Spacing"), core::kPrimitiveGridSpacingLinked,
             grid_spacing_linked_);
  add_toggle(QStringLiteral("Vertical Lines"), core::kPrimitiveGridVerticalLines,
             grid_vertical_lines_);
  add_toggle(QStringLiteral("Horizontal Lines"), core::kPrimitiveGridHorizontalLines,
             grid_horizontal_lines_);
  pair_property_rows(layout, grid_vertical_lines_, grid_horizontal_lines_);
  const core::PrimitiveIntent defaults;
  bind_check_default(grid_spacing_linked_, defaults.grid_spacing_linked);
  bind_check_default(grid_vertical_lines_, defaults.grid_vertical_lines);
  bind_check_default(grid_horizontal_lines_, defaults.grid_horizontal_lines);
  // Random variation is low-frequency: its rows are built inside a closed fold.
  auto* variation = new CollapsibleAttributeSection(QStringLiteral("Variation"), [&](QWidget* parent) {
    auto* content = new QWidget(parent);
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(4);
    auto* random_move = pair_row(column);
    add_number(random_move, QStringLiteral("Random Move X"),
               core::kPrimitiveGridRandomOffsetX, 0.0, 0.0);
    add_number(random_move, QStringLiteral("Y"),
               core::kPrimitiveGridRandomOffsetY, 0.0, 0.0);
    auto* scale = pair_row(column);
    add_number(scale, QStringLiteral("Random Scale"),
               core::kPrimitiveGridRandomScale, 0.0, 0.0);
    add_number(scale, QStringLiteral("Scale Bias"),
               core::kPrimitiveGridRandomScaleBias, 0.0, -1.0);
    auto* rotation = pair_row(column);
    add_number(rotation, QStringLiteral("Random Rotation"),
               core::kPrimitiveGridRandomRotation, 0.0, 0.0);
    add_number(rotation, QStringLiteral("Seed"),
               core::kPrimitiveSeed, 1.0, 0.0, true);
    return content;
  }, properties);
  variation->setObjectName(QStringLiteral("lineGridVariation"));
  variation->setDefaultExpanded(false);
  layout->addWidget(variation);
}

std::size_t ObjectTypePropertiesPanel::refresh_grid_controls(
    const std::vector<core::PropertyDescriptor>& descriptors) {
  const auto descriptor = [&](std::string_view id) {
    return std::ranges::find(descriptors, id, &core::PropertyDescriptor::id);
  };
  std::size_t visible{};
  const auto mode = descriptor(core::kPrimitiveGridSpacingMode);
  grid_spacing_mode_->setVisible(mode != descriptors.end());
  if (mode != descriptors.end()) {
    ++visible;
    set_combo_choice(*grid_spacing_mode_, &*mode);
  }
  const auto refresh_toggle = [&](MixedStateCheckBox* control,
                                  std::string_view id) {
    const auto found = descriptor(id);
    const bool available = found != descriptors.end();
    control->setVisible(available);
    if (!available) return;
    ++visible;
    control->setCheckState(found->mixed ? Qt::PartiallyChecked
        : std::get<bool>(*found->common_value) ? Qt::Checked : Qt::Unchecked);
  };
  refresh_toggle(grid_spacing_linked_, core::kPrimitiveGridSpacingLinked);
  refresh_toggle(grid_vertical_lines_, core::kPrimitiveGridVerticalLines);
  refresh_toggle(grid_horizontal_lines_, core::kPrimitiveGridHorizontalLines);
  for (auto* key : grid_keys_) key->refresh();
  return visible;
}

}  // namespace vecto::ui::windows
