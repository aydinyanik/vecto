#include "slice001_controls.hpp"
#include "solved_camera_field.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/camera_lens.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/spatial_scene.hpp"

namespace vecto::ui::windows {

bool ObjectTypePropertiesPanel::pattern_field_visible(std::string_view id,
    const std::vector<core::PropertyDescriptor>&) const {
  if (!id.starts_with("primitive.pattern.")) return true;
  const auto& document = editor_.session.displayed_document();
  return std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& owner) {
    const auto* primitive = document.find_primitive(owner);
    return primitive && core::primitive_property_visible(*primitive, id);
  });
}

void ObjectTypePropertiesPanel::setup_pattern_grid_controls(QWidget* parent, QVBoxLayout* layout) {
  if (!supports("primitive.pattern.mode")) return;
  const core::PatternGridIntent defaults;
  // Frame heads the shared Width/Height rows the constructor already added.
  const auto number_row = [this](std::string_view id) -> QWidget* {
    const auto found = std::ranges::find(fields_, id, &NumberField::id);
    return found == fields_.end() ? nullptr : found->control;
  };
  auto* width = number_row(core::kPrimitiveWidth);
  auto* height = number_row(core::kPrimitiveHeight);
  if (width && height && layout->indexOf(width) >= 0 && layout->indexOf(height) >= 0) {
    layout->insertWidget(layout->indexOf(width), new AttributeGroupTitle(QStringLiteral("Frame"), parent));
    pair_property_rows(layout, width, height);
  }
  const auto rows = [layout] {
    auto* column = new QVBoxLayout;
    column->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(column);
    return column;
  };
  auto* frame = rows();
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Pattern"), parent));
  auto* pattern = rows();
  pattern_details_title_ = new AttributeGroupTitle(QStringLiteral("Mode Details"), parent);
  layout->addWidget(pattern_details_title_);
  auto* details = rows();
  // Variation and palette indexing are low-frequency; build them inside a closed fold.
  QWidget* variation_parent{};
  QVBoxLayout* variation{};
  auto* variation_section = new CollapsibleAttributeSection(QStringLiteral("Variation and Indexing"), [&](QWidget* section) {
    variation_parent = new QWidget(section);
    variation = new QVBoxLayout(variation_parent);
    variation->setContentsMargins(0, 0, 0, 0);
    variation->setSpacing(4);
    return variation_parent;
  }, parent);
  variation_section->setObjectName(QStringLiteral("patternGridVariation"));
  variation_section->setDefaultExpanded(false);
  layout->addWidget(variation_section);
  const auto in = [](std::string_view field, std::initializer_list<std::string_view> names) {
    return std::ranges::find(names, field) != names.end();
  };
  std::vector<std::pair<std::string_view, QWidget*>> placed;
  const auto row_for = [&placed](std::string_view field) -> QWidget* {
    const auto found = std::ranges::find(placed, field, &std::pair<std::string_view, QWidget*>::first);
    return found == placed.end() ? nullptr : found->second;
  };
  QHBoxLayout* gaps{};
  for (const auto& spec : core::pattern_grid_properties()) {
    if (!supports(spec.id)) continue;
    if (spec.id == "primitive.pattern.offset_x" || spec.id == "primitive.pattern.offset_y" ||
        spec.id == "primitive.pattern.rotation" || spec.id == "primitive.pattern.shear") continue;
    const auto label = QString::fromUtf8(spec.label.data(), spec.label.size());
    const auto id = std::string(spec.id);
    const auto field_name = spec.id.substr(std::string_view("primitive.pattern.").size());
    const bool varies = in(field_name, {"jitter", "seed", "index_mode", "color_groups"});
    QVBoxLayout* target = in(field_name, {"output", "clip"}) ? frame
        : in(field_name, {"mode", "size", "aspect", "angle", "gap_x", "gap_y", "constrain_gaps"}) ? pattern
        : varies ? variation : details;
    QWidget* owner = varies ? variation_parent : parent;
    if (target == details) pattern_detail_ids_.push_back(id);
    if (spec.id == "primitive.pattern.gap_x") {
      pattern_gap_row_ = new QWidget(parent);
      pattern_gap_row_->setObjectName(QStringLiteral("PatternGridGaps"));
      gaps = new QHBoxLayout(pattern_gap_row_);
      gaps->setContentsMargins(0, 0, 0, 0);
      gaps->setSpacing(5);
      pattern->addWidget(pattern_gap_row_);
    }
    if (spec.boolean) {
      pattern_constrain_gaps_ = new MixedStateCheckBox(label, pattern_gap_row_);
      pattern_constrain_gaps_->setObjectName(QStringLiteral("Object_") + QString::fromStdString(id));
      pattern_constrain_gaps_->setAccessibleName(QStringLiteral("Constrain Pattern Grid gaps"));
      pattern_constrain_gaps_->setToolTip(QStringLiteral("Use Gap X for both axes. Uncheck to edit Y independently."));
      pattern_constrain_gaps_->setTristate(true);
      bind_check_default(pattern_constrain_gaps_, defaults.constrain_gaps);
      pattern_constrain_gaps_key_ = authored_property_key(editor_, id, changed_, failed_,
          pattern_constrain_gaps_, pattern_constrain_gaps_);
      gaps->addWidget(pattern_constrain_gaps_);
      connect(pattern_constrain_gaps_, &QCheckBox::checkStateChanged, this, [this, id](Qt::CheckState state) {
        if (refreshing_ || state == Qt::PartiallyChecked) return;
        const auto result = editor_.properties.set_properties({{id, state == Qt::Checked}}, "Constrain Pattern Grid Gaps");
        if (!result.ok) failed_(QString::fromStdString(result.message));
        else changed_();
      });
      continue;
    }
    if (spec.choices.empty()) {
      const bool gap = spec.id == "primitive.pattern.gap_x" || spec.id == "primitive.pattern.gap_y";
      add_number(gap ? static_cast<QBoxLayout*>(gaps) : target, label,
          spec.id, spec.read(defaults), spec.minimum, spec.discrete);
      if (!gap) placed.emplace_back(field_name, fields_.back().control);
      if (spec.id == "primitive.pattern.gap_y") pattern_gap_y_ = fields_.back().control;
      auto* field = fields_.back().control->editor();
      field->setRange(spec.minimum, spec.maximum);
      field->setSingleStep(spec.step);
      field->setScrubStep(spec.step);
      field->setAccessibleName(QStringLiteral("Pattern Grid ") + label);
      field->setToolTip(label + QStringLiteral(" · Alt-click or right-click to keyframe"));
      if (spec.id.ends_with(".size")) field->setToolTip(QStringLiteral(
          "Tile scale. Dense periodic patterns use a bounded, centered patch of at most 32,768 cells."));
      if (spec.id.ends_with(".depth")) field->setToolTip(QStringLiteral(
          "Add more tiles to Penrose and Hat patches. Higher depths grow the finite patch; Width/Height clip it."));
      if (spec.id.ends_with(".color_groups")) field->setToolTip(QStringLiteral(
          "Number of slots sampled evenly across an Index gradient. Three slots sample its start, middle and end."));
      if (spec.id.ends_with(".growth")) field->setToolTip(QStringLiteral(
          "0: evenly spaced rings. Positive/negative values vary logarithmic radial spacing."));
      if (spec.id.ends_with(".gap_x") || spec.id.ends_with(".gap_y"))
        field->setToolTip(QStringLiteral("Fraction of each cell inset along this pattern axis (0–0.95)."));
      continue;
    }
    auto* row = new QWidget(owner);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    auto* caption = new QLabel(label, row);
    auto* choice = new QComboBox(row);
    choice->setObjectName(QStringLiteral("Object_") + QString::fromStdString(id));
    choice->setAccessibleName(QStringLiteral("Pattern Grid ") + label);
    if (spec.id.ends_with(".index_mode")) choice->setToolTip(QStringLiteral(
        "Pattern: native lattice or tile roles. Tile Type: shape families. Orientation: tile directions. "
        "Sequential: visible tile order. Use an Index fill or stroke gradient for colors."));
    choice->addItems(QString::fromUtf8(spec.choices.data(), spec.choices.size()).split('|'));
    choice->setPlaceholderText(QStringLiteral("—"));
    initialize_property(choice, static_cast<int>(spec.read(defaults)));
    caption->setBuddy(choice);
    auto* key = authored_property_key(editor_, id, changed_, failed_, choice, choice, true);
    line->addWidget(caption);
    line->addWidget(choice, 1);
    target->addWidget(row);
    placed.emplace_back(field_name, row);
    pattern_choices_.push_back({id, choice, key});
    connect(choice, &QComboBox::currentIndexChanged, this, [this, id](int index) {
      if (refreshing_ || index < 0) return;
      const auto result = editor_.properties.set_properties({{id, static_cast<double>(index)}}, "Set Pattern Grid");
      if (!result.ok) failed_(QString::fromStdString(result.message));
      else changed_();
    });
  }
  const auto pair = [&](QVBoxLayout* column, std::string_view first, std::string_view second) {
    auto* a = row_for(first);
    auto* b = row_for(second);
    if (a && b) pair_property_rows(column, a, b);
  };
  pair(pattern, "size", "aspect");
  pair(details, "brick_ratio", "stagger");
  pair(details, "row_offset_1", "row_offset_2");
  pair(details, "row_offset_3", "row_offset_4");
  pair(details, "rings", "spokes");
  pair(details, "inner", "sweep");
  pair(details, "growth", "twist");
  pair(details, "sites", "relaxation");
  pair(variation, "jitter", "seed");
  // Variation first, then the palette index rows (same layout, no reparenting).
  for (const auto field : {"index_mode", "color_groups"})
    if (auto* row = row_for(field)) { variation->removeWidget(row); variation->addWidget(row); }
}

std::size_t ObjectTypePropertiesPanel::refresh_pattern_grid_controls(const std::vector<core::PropertyDescriptor>& descriptors) {
  std::size_t visible = 0;
  if (pattern_details_title_)
    pattern_details_title_->setVisible(std::ranges::any_of(pattern_detail_ids_, [&](const std::string& id) {
      return std::ranges::find(descriptors, id, &core::PropertyDescriptor::id) != descriptors.end() &&
          pattern_field_visible(id, descriptors);
    }));
  if (pattern_constrain_gaps_) {
    const auto found = std::ranges::find(descriptors, "primitive.pattern.constrain_gaps", &core::PropertyDescriptor::id);
    const bool available = found != descriptors.end();
    pattern_gap_row_->setVisible(available);
    if (available) {
      const QSignalBlocker block(pattern_constrain_gaps_);
      const bool constrained = !found->mixed && std::get<bool>(*found->common_value);
      pattern_constrain_gaps_->setCheckState(found->mixed ? Qt::PartiallyChecked
          : constrained ? Qt::Checked : Qt::Unchecked);
      pattern_gap_y_->setEnabled(!found->mixed && !constrained);
      if (pattern_constrain_gaps_key_) pattern_constrain_gaps_key_->refresh();
      ++visible;
    }
  }
  for (auto& field : pattern_choices_) {
    const auto found = std::ranges::find(descriptors, field.id, &core::PropertyDescriptor::id);
    const bool available = found != descriptors.end() && pattern_field_visible(field.id, descriptors);
    field.control->parentWidget()->setVisible(available);
    if (!available) continue;
    const QSignalBlocker block(field.control);
    field.control->setCurrentIndex(found->mixed ? -1 : static_cast<int>(std::get<double>(*found->common_value)));
    if (field.key) field.key->refresh();
    ++visible;
  }
  return visible;
}

bool ObjectTypePropertiesPanel::perspective_field_visible(std::string_view id) const {
  const bool horizontal_vp = id == "perspective.vanishing.x";
  const bool vertical_vp = id == "perspective.vanishing.y.x" || id == "perspective.vanishing.y.y";
  if (!horizontal_vp && !vertical_vp) return true;
  const auto& doc = editor_.session.displayed_document();
  return std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& owner) {
    const auto* group = doc.find_group(owner);
    if (!group || !group->perspective || group->perspective->role != core::PerspectiveRole::grid) return false;
    return horizontal_vp ? group->perspective->mode != core::PerspectiveMode::one_point
        : group->perspective->mode == core::PerspectiveMode::three_point;
  });
}

QString ObjectTypePropertiesPanel::perspective_field_label(std::string_view id, QString label) const {
  if (id == "perspective.origin.y" || id == "perspective.vanishing.y.y" || id == "perspective.position.y")
    return QStringLiteral("Y");
  if (id == "perspective.position.z") return QStringLiteral("Z");
  return label;
}

double ObjectTypePropertiesPanel::perspective_view_value(std::size_t index) const {
  return index == 0 ? editor_.perspective.perspective_grid_size()
      : index == 1 ? editor_.perspective.perspective_guide_extent() : editor_.perspective.perspective_guide_height();
}

void ObjectTypePropertiesPanel::set_perspective_view_value(std::size_t index, double value) {
  if (index == 0) editor_.perspective.set_perspective_grid_size(value);
  else if (index == 1) editor_.perspective.set_perspective_guide_extent(value);
  else editor_.perspective.set_perspective_guide_height(value);
}

void ObjectTypePropertiesPanel::setup_perspective_view_controls(QVBoxLayout* layout) {
  if (!supports("perspective.mode")) return;
  auto* row = new QHBoxLayout;
  row->setSpacing(5); layout->addLayout(row);
  for (std::size_t i = 0; i < perspective_view_fields_.size(); ++i) {
    if (i == 1) {
      row = new QHBoxLayout;
      row->setSpacing(5); layout->addLayout(row);
    }
    const auto label = i == 0 ? QStringLiteral("Grid Size")
        : i == 1 ? QStringLiteral("Guide Extent") : QStringLiteral("Guide Height");
    auto* number = vecto::ui::make_numeric_field(label, i == 0 ? 24.0 : 480.0, {
        .object_name=i == 0 ? QStringLiteral("PerspectiveGridSize")
            : i == 1 ? QStringLiteral("PerspectiveGuideExtent") : QStringLiteral("PerspectiveGuideHeight"),
        .minimum=i == 0 ? 1.0 : 24.0, .maximum=i == 0 ? 10000.0 : 100000.0, .decimals=2, .step=1}, nullptr);
    perspective_view_fields_[i].control = number;
    auto* field = number->editor();
    field->setToolTip(i == 0
        ? QStringLiteral("Grid cell spacing in plane units. Changes the guides and grid snapping without changing the projection or its depth.")
        : i == 1 ? QStringLiteral("Guide coverage along the receding X and Z axes. Does not change the wall height or projection.")
        : QStringLiteral("Vertical guide coverage in scene units. Adjusts the top of the walls independently of their depth and Unit Scale."));
    field->setValue(perspective_view_value(i));
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, i](double value) {
      if (refreshing_) return;
      auto& start = perspective_view_fields_[i].gesture_start;
      if (!start) start = perspective_view_value(i);
      set_perspective_view_value(i, value); preview_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this, i] {
      auto& start = perspective_view_fields_[i].gesture_start;
      if (!start) return;
      start.reset();
      QSettings().setValue(i == 0 ? QStringLiteral("view/perspectiveGridSize")
          : i == 1 ? QStringLiteral("view/perspectiveExtent") : QStringLiteral("view/perspectiveHeight"),
          perspective_view_value(i));
      changed_();
    });
    field->setEditingCanceledCallback([this, i] {
      auto& start = perspective_view_fields_[i].gesture_start;
      if (!start) return;
      set_perspective_view_value(i, *start); start.reset(); changed_();
    });
    row->addWidget(number);
  }
}

void ObjectTypePropertiesPanel::setup_perspective_controls(QWidget* parent, QVBoxLayout* layout) {
  const auto choice = [&](const char* id, const char* title, QStringList values,
                          int default_index, bool boolean = false, QVBoxLayout* into = nullptr) -> QComboBox* {
    if (!supports(id)) return nullptr;
    auto* row = new QWidget(parent);
    auto* line = new QHBoxLayout(row); line->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel(QString::fromLatin1(title), row);
    auto* field = new QComboBox(row);
    for (const auto& value : values) field->addItem(value, value);
    field->setObjectName(QStringLiteral("Object_") + id);
    field->setAccessibleName(label->text()); field->setPlaceholderText(QStringLiteral("—"));
    initialize_property(field, default_index); label->setBuddy(field);
    line->addWidget(label); line->addWidget(field, 1); (into ? into : layout)->addWidget(row);
    auto* key = authored_property_key(editor_, id, changed_, failed_, field, field);
    perspective_choices_.push_back({id, field, key, boolean});
    connect(field, &QComboBox::activated, this, [this, field, property = std::string(id), boolean](int index) {
      if (refreshing_ || index < 0) return;
      const core::PropertyValue value = boolean ? core::PropertyValue{index != 0}
          : core::PropertyValue{field->currentData().toString().toStdString()};
      const auto result = editor_.properties.set_properties({{property, value}}, "Edit Projection");
      if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
    });
    return field;
  };
  if (supports("perspective.mode")) layout->addWidget(new AttributeGroupTitle(QStringLiteral("Projection"), parent));
  if (auto* mode = choice("perspective.mode", "Perspective", {"one-point", "two-point", "three-point"}, 1)) {
    mode->setItemText(0, QStringLiteral("Single Point"));
    mode->setItemText(1, QStringLiteral("Two Point"));
    mode->setItemText(2, QStringLiteral("Three Point"));
  }
  choice("perspective.orientation", "Plane", {"XY", "ZY", "XZ"}, 0);
  choice("perspective.facing", "Facing", {"Normal", "Reversed"}, 0, true);
  // Camera: projection and lens, depth of field, then framing and clipping in a closed fold.
  if (supports("camera.projection")) layout->addWidget(new AttributeGroupTitle(QStringLiteral("Projection"), parent));
  if (auto* projection = choice("camera.projection", "Projection", {"perspective", "orthographic"}, 0)) {
    projection->setItemText(0, QStringLiteral("Perspective"));
    projection->setItemText(1, QStringLiteral("Orthographic"));
  }
  const auto framed = [](std::string_view id) {
    return id.starts_with("camera.overscan_") || id == "camera.near_clip" || id == "camera.far_clip" ||
        id == "camera.lens_squeeze_ratio";
  };
  QVBoxLayout* framing{};
  CollapsibleAttributeSection* framing_section{};
  if (std::ranges::any_of(core::kCameraNumbers, [&](const auto& spec) { return framed(spec.id) && supports(spec.id); })) {
    framing_section = new CollapsibleAttributeSection(QStringLiteral("Framing and Clipping"), [&](QWidget* section) {
      auto* content = new QWidget(section);
      framing = new QVBoxLayout(content);
      framing->setContentsMargins(0, 0, 0, 0);
      framing->setSpacing(4);
      return content;
    }, parent);
    framing_section->setObjectName(QStringLiteral("cameraFraming"));
    framing_section->setDefaultExpanded(false);
  }
  // Lens distortion (TRACK-004; camera_intent.hpp): the model and its terms in a closed fold.
  QVBoxLayout* distortion{};
  CollapsibleAttributeSection* distortion_section{};
  if (supports(core::kCameraLensModel)) {
    distortion_section = new CollapsibleAttributeSection(QStringLiteral("Lens Distortion"), [&](QWidget* section) {
      auto* content = new QWidget(section);
      distortion = new QVBoxLayout(content);
      distortion->setContentsMargins(0, 0, 0, 0);
      distortion->setSpacing(4);
      return content;
    }, parent);
    distortion_section->setObjectName(QStringLiteral("cameraLensDistortion"));
    distortion_section->setDefaultExpanded(false);
    QStringList ids;
    for (const auto id : core::kLensModelIds) ids << QString::fromUtf8(id.data(), qsizetype(id.size()));
    if (auto* model = choice(core::kCameraLensModel.data(), "Lens Model", ids, 0, false, distortion))
      for (int i = 0; i < model->count(); ++i)
        model->setItemText(i, QString::fromUtf8(core::kLensModelLabels[std::size_t(i)].data(), qsizetype(core::kLensModelLabels[std::size_t(i)].size())));
  }
  bool depth_of_field = false;
  const auto add_depth_of_field = [&] {
    if (depth_of_field || !supports("camera.depth_of_field")) return;
    depth_of_field = true;
    layout->addWidget(new AttributeGroupTitle(QStringLiteral("Depth of Field"), parent));
    choice("camera.depth_of_field", "Depth of Field", {"Off", "On"}, 0, true);
  };
  QHBoxLayout* lens_pair{};
  for (const auto& spec : core::kCameraNumbers) {
    if (!supports(spec.id)) continue;
    if (spec.id == "camera.focus_distance") add_depth_of_field();
    // Bokeh shape (camera_intent.hpp): the iris rows follow the f-stop they shape.
    if (spec.id == "camera.aperture_blades")
      if (auto* bokeh = choice(core::kCameraBokeh.data(), "Bokeh", {"gaussian", "aperture"}, 0)) {
        bokeh->setItemText(0, QStringLiteral("Gaussian"));
        bokeh->setItemText(1, QStringLiteral("Aperture"));
      }
    const bool lens_term = distortion && core::camera_distortion_property(spec.id);
    QVBoxLayout* target = lens_term ? distortion : framing && framed(spec.id) ? framing : layout;
    if (spec.id == "camera.horizontal_aperture" || spec.id == "camera.horizontal_film_offset" ||
        spec.id == "camera.overscan_left" || spec.id == "camera.overscan_top" || spec.id == "camera.near_clip" ||
        spec.id == "camera.focus_distance" || spec.id == "camera.distortion_k1" || spec.id == "camera.distortion_k3" ||
        spec.id == "camera.distortion_p1" || spec.id == "camera.aperture_blades" || spec.id == "camera.aperture_rotation") {
      lens_pair = new QHBoxLayout;
      lens_pair->setSpacing(4); target->addLayout(lens_pair);
    }
    add_number(lens_pair ? static_cast<QBoxLayout*>(lens_pair) : target,
        QString::fromUtf8(spec.label.data(), spec.label.size()), spec.id, spec.initial, spec.minimum);
    if (spec.id == "camera.vertical_aperture" || spec.id == "camera.vertical_film_offset" ||
        spec.id == "camera.overscan_right" || spec.id == "camera.overscan_bottom" || spec.id == "camera.far_clip" ||
        spec.id == "camera.f_stop" || spec.id == "camera.distortion_k2" || spec.id == "camera.distortion_k3" ||
        spec.id == "camera.distortion_p2" || spec.id == "camera.blade_curvature" || spec.id == "camera.aperture_aspect")
      lens_pair = nullptr;
    auto* field = fields_.back().control->editor();
    field->setRange(spec.minimum, spec.maximum);
    const double step = spec.step;
    field->setSingleStep(step); field->setScrubStep(step);
    field->setScrubModifierSteps(step * .1, step * 10);
    if (lens_term) field->setDecimals(step < .001 ? 5 : 4);
    if (spec.held) {
      // Whole counts over a short range (Blades 0-16): eight pixels of drag per count, so a
      // pen can stop on each one; the document rounds to the nearest count.
      field->setDecimals(0);
      field->setScrubStep(step / 8);
      field->setScrubModifierSteps(step / 16, step / 2);
    }
    if (spec.id == "camera.aperture_rotation") field->setSuffix(QStringLiteral("°"));
    if (spec.id == "camera.f_stop") {
      field->setPrefix(QStringLiteral("f/"));
      field->setToolTip(QStringLiteral("Focal length / lens diameter. Lower f-numbers increase depth-of-field blur."));
    } else if (spec.id.starts_with("camera.overscan_")) {
      field->setToolTip(QStringLiteral("Extra film-gate fraction on this edge; 0.1 adds 10%."));
    }
  }
  add_depth_of_field();
  // The orthographic size sits with the focal length it replaces.
  const auto number_row = [this](std::string_view id) -> QWidget* {
    const auto found = std::ranges::find(fields_, id, &NumberField::id);
    return found == fields_.end() ? nullptr : found->control;
  };
  if (auto* focal = number_row("camera.focal_length"), *height = number_row("camera.orthographic_height");
      focal && height && layout->indexOf(focal) >= 0 && layout->indexOf(height) >= 0) {
    layout->removeWidget(height);
    layout->insertWidget(layout->indexOf(focal) + 1, height);
  }
  // A Solved Camera's focal length in source pixels and its field of view share the focal row.
  if (auto* focal = number_row("camera.focal_length"); focal && layout->indexOf(focal) >= 0) {
    auto* row = new QWidget(parent);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0); line->setSpacing(6);
    const int at = layout->indexOf(focal);
    layout->removeWidget(focal);
    line->addWidget(focal, 1); line->addWidget(make_solved_focal_readout(row));
    layout->insertWidget(at, row);
  }
  if (framing_section) layout->addWidget(framing_section);
  if (distortion) {
    // What the lens cannot do on this artboard (core camera_lens_diagnostic), refreshed with the fold.
    auto* note = new QLabel(parent);
    note->setObjectName(QStringLiteral("cameraLensDiagnostic")); note->setWordWrap(true); note->setTextFormat(Qt::PlainText); note->hide();
    distortion->addWidget(note);
  }
  if (distortion_section) layout->addWidget(distortion_section);
  const core::PerspectiveIntent defaults;
  QHBoxLayout* coordinates{};
  bool frame_title = false;
  for (const auto& spec : core::kPerspectiveNumbers) {
    if (!supports(spec.property)) continue;
    if (!frame_title) {
      frame_title = true;
      layout->addWidget(new AttributeGroupTitle(QStringLiteral("Frame"), parent));
    }
    if (spec.property == "perspective.origin.x" || spec.property == "perspective.vanishing.y.x" ||
        spec.property == "perspective.position.x") {
      coordinates = new QHBoxLayout;
      coordinates->setSpacing(5); layout->addLayout(coordinates);
    }
    add_number(coordinates ? static_cast<QBoxLayout*>(coordinates) : layout,
        perspective_field_label(spec.property, QString::fromUtf8(spec.label.data(), spec.label.size())),
        spec.property, defaults.*spec.member, spec.low);
    auto* field = fields_.back().control->editor();
    field->setRange(spec.low, spec.high);
    field->setSingleStep(spec.step);
    field->setScrubStep(spec.step);
    field->setScrubModifierSteps(spec.step * .1, spec.step * 10);
    if (spec.property == "perspective.unit_scale") field->setToolTip(QStringLiteral(
        "Authored projection calibration: scales projected artwork and changes foreshortening. Use Grid Size for cell spacing, and Guide Extent / Guide Height for visible coverage."));
    if (spec.property == "perspective.origin.y" || spec.property == "perspective.vanishing.y.y" ||
        spec.property == "perspective.position.z") coordinates = nullptr;
  }
  setup_perspective_view_controls(layout);
  const auto* selected = editor_.session.inspected_selection().primary ? editor_.session.document().find_group(*editor_.session.inspected_selection().primary) : nullptr;
  if (selected && selected->perspective && selected->perspective->role == core::PerspectiveRole::plane) {
    auto* draw = new QPushButton(QStringLiteral("Draw on This Plane"), parent);
    draw->setObjectName(QStringLiteral("DrawOnPerspectivePlane")); layout->addWidget(draw);
    connect(draw, &QPushButton::clicked, this, [this] {
      const auto result = editor_.perspective.set_drawing_plane(editor_.session.inspected_selection().primary);
      if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
    });
  }
}

std::size_t ObjectTypePropertiesPanel::refresh_perspective_controls(const std::vector<core::PropertyDescriptor>& descriptors) {
  for (const auto& choice : perspective_choices_) {
    const auto found = std::ranges::find(descriptors, choice.id, &core::PropertyDescriptor::id);
    const QSignalBlocker block(choice.field);
    choice.field->setCurrentIndex(found == descriptors.end() || found->mixed || !found->common_value ? -1 :
        choice.boolean ? (std::get<bool>(*found->common_value) ? 1 : 0) :
        choice.field->findData(QString::fromStdString(std::get<std::string>(*found->common_value))));
    if (choice.key) choice.key->refresh();
  }
  if (auto* note = findChild<QLabel*>(QStringLiteral("cameraLensDiagnostic"))) {
    const auto primary = editor_.session.inspected_selection().primary;
    // The lens the frame draws with (a Solved Camera's graph writes live in the frame's cards).
    const core::CameraIntent* drawn{};
    const auto& shown = editor_.session.displayed_document();
    if (const auto* board = primary ? shown.owning_artboard(*primary) : nullptr; board && board->output_camera == primary)
      for (const auto& item : editor_.frame.scene().items.view())
        if (item.spatial_card && item.artboard_owner == board->id) { drawn = &item.spatial_card->camera.lens; break; }
    const auto text = primary ? core::camera_lens_diagnostic(shown, *primary, drawn) : std::string{};
    note->setText(QString::fromStdString(text)); note->setVisible(!text.empty());
  }
  for (std::size_t i = 0; i < perspective_view_fields_.size(); ++i) {
    const auto& view = perspective_view_fields_[i];
    if (!view.control || view.gesture_start) continue;
    const QSignalBlocker block(view.control->editor());
    view.control->editor()->setValue(perspective_view_value(i));
  }
  return perspective_choices_.size();
}

bool ObjectTypePropertiesPanel::qr_field_visible(std::string_view id) const {
  if (!id.starts_with("primitive.qr.")) return true;
  const auto& document = editor_.session.displayed_document();
  return std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& owner) {
    const auto* p = document.find_primitive(owner);
    return p && core::primitive_property_visible(*p, id);
  });
}

void ObjectTypePropertiesPanel::set_qr_property(const std::string& id, core::PropertyValue value) {
  if (refreshing_) return;
  const auto result = editor_.properties.set_properties({{id, std::move(value)}}, "Edit QR Code");
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void ObjectTypePropertiesPanel::setup_qr_code_controls(QWidget* parent, QVBoxLayout* layout) {
  if (!supports("primitive.qr.type")) return;
  // Content (type and payload) first, then the Symbol settings and status.
  const auto symbol = [](std::string_view id) {
    return id == "primitive.qr.size" || id == "primitive.qr.correction" || id == "primitive.qr.quiet_zone";
  };
  std::vector<const core::QrCodeProperty*> ordered;
  for (const auto& spec : core::qr_code_properties()) if (!symbol(spec.id)) ordered.push_back(&spec);
  for (const auto& spec : core::qr_code_properties()) if (symbol(spec.id)) ordered.push_back(&spec);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Content"), parent));
  for (const auto* entry : ordered) {
    const auto& spec = *entry;
    if (!supports(spec.id)) continue;
    if (spec.id == "primitive.qr.size")
      layout->addWidget(new AttributeGroupTitle(QStringLiteral("Symbol"), parent));
    const auto id = std::string(spec.id);
    const auto initial = spec.read(core::QrCodeIntent{});
    const auto label = QString::fromUtf8(spec.label.data(), spec.label.size());
    if (std::holds_alternative<double>(initial) && spec.choices.empty()) {
      add_number(layout, label, spec.id, std::get<double>(initial), spec.minimum, spec.discrete);
      auto* field = fields_.back().control->editor();
      field->setRange(spec.minimum, spec.maximum);
      field->setSingleStep(spec.step); field->setScrubStep(spec.step);
      field->setToolTip(id == "primitive.qr.quiet_zone" ? QStringLiteral("Clear margin in modules, included in Size. Keep a light background behind the code.")
          : QStringLiteral("Alt-click or right-click to keyframe"));
      continue;
    }
    auto* row = new QWidget(parent);
    auto* column = new QVBoxLayout(row);
    column->setContentsMargins(0, 0, 0, 0); column->setSpacing(3);
    layout->addWidget(row);
    auto* title = std::holds_alternative<bool>(initial) ? nullptr : new QLabel(label, row);
    if (title) column->addWidget(title);
    if (std::holds_alternative<std::string>(initial)) {
      if (id == "primitive.qr.text" || id == "primitive.qr.address") add_qr_text<QPlainTextEdit>(row, column, spec, title);
      else add_qr_text<QLineEdit>(row, column, spec, title);
    } else if (std::holds_alternative<bool>(initial)) {
      auto* field = new MixedStateCheckBox(label, row);
      field->setObjectName(QStringLiteral("Object_") + QString::fromStdString(id));
      initialize_property(field, std::get<bool>(initial));
      column->addWidget(field);
      auto* key = authored_property_key(editor_, id, changed_, failed_, field, field, true);
      connect(field, &QCheckBox::checkStateChanged, this, [this, id](Qt::CheckState state) {
        if (state != Qt::PartiallyChecked) set_qr_property(id, state == Qt::Checked);
      });
      qr_controls_.push_back({id, row, key, [field](const core::PropertyDescriptor& d) {
        const QSignalBlocker block(field);
        field->setCheckState(d.mixed ? Qt::PartiallyChecked : std::get<bool>(*d.common_value) ? Qt::Checked : Qt::Unchecked);
      }});
    } else {
      auto* field = new QComboBox(row);
      title->setBuddy(field);
      field->setObjectName(QStringLiteral("Object_") + QString::fromStdString(id));
      field->setAccessibleName(QStringLiteral("QR Code ") + label);
      field->addItems(QString::fromUtf8(spec.choices.data(), spec.choices.size()).split('|'));
      field->setPlaceholderText(QStringLiteral("—"));
      initialize_property(field, static_cast<int>(std::get<double>(initial)));
      column->addWidget(field);
      auto* key = authored_property_key(editor_, id, changed_, failed_, field, field, true);
      connect(field, &QComboBox::currentIndexChanged, this, [this, id](int index) {
        if (index >= 0) set_qr_property(id, static_cast<double>(index));
      });
      qr_controls_.push_back({id, row, key, [field](const core::PropertyDescriptor& d) {
        const QSignalBlocker block(field);
        field->setCurrentIndex(d.mixed ? -1 : static_cast<int>(std::get<double>(*d.common_value)));
      }});
    }
  }
  qr_status_ = new QLabel(parent);
  qr_status_->setObjectName(QStringLiteral("QrCodeStatus"));
  qr_status_->setWordWrap(true); layout->addWidget(qr_status_);
  const auto number_row = [this](std::string_view id) -> QWidget* {
    const auto found = std::ranges::find(fields_, id, &NumberField::id);
    return found == fields_.end() ? nullptr : found->control;
  };
  for (const auto& [first, second] : {std::pair{"primitive.qr.latitude", "primitive.qr.longitude"},
                                      std::pair{"primitive.qr.size", "primitive.qr.quiet_zone"}})
    if (auto* a = number_row(first), *b = number_row(second); a && b) pair_property_rows(layout, a, b);
}

std::size_t ObjectTypePropertiesPanel::refresh_qr_code_controls(const std::vector<core::PropertyDescriptor>& descriptors) {
  std::size_t count{};
  for (auto& field : qr_controls_) {
    const auto found = std::ranges::find(descriptors, field.id, &core::PropertyDescriptor::id);
    const bool available = found != descriptors.end() && qr_field_visible(field.id);
    field.row->setVisible(available);
    if (!available) continue;
    field.refresh(*found);
    if (field.key) field.key->refresh();
    ++count;
  }
  if (qr_status_) {
    const core::QrCodeIntent* intent{};
    std::size_t selected{};
    for (const auto& id : editor_.session.inspected_selection().ordered) {
      const auto* p = editor_.session.displayed_document().find_primitive(id);
      if (p && p->kind == core::PrimitiveKind::qr_code) { intent = &p->qr_code; ++selected; }
    }
    qr_status_->setVisible(selected != 0);
    if (selected != 1) {
      qr_status_intent_.reset();
      qr_status_->setText(QStringLiteral("Multiple QR Codes · fields edit all eligible objects."));
    } else if (!qr_status_intent_ || *qr_status_intent_ != *intent) {
      qr_status_intent_ = *intent;
      const auto symbol = core::encode_qr_code(*intent);
      qr_status_->setText(symbol.error.empty()
          ? QStringLiteral("%1 × %1 modules · vector geometry\nUse dark modules on a light background; retain the clear margin.").arg(symbol.modules)
          : QString::fromStdString(symbol.error));
    }
  }
  return count;
}

void ObjectTypePropertiesPanel::recording_result(core::ActionResult result) {
  if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}

QPushButton* ObjectTypePropertiesPanel::recording_button(QBoxLayout* row, QString label, QString name,
                              std::function<void()> command) {
  auto* button=new QPushButton(std::move(label)); button->setObjectName(std::move(name));
  button->setAccessibleName(button->text()); row->addWidget(button);
  connect(button,&QPushButton::clicked,this,[this,button,command=std::move(command)] {
    ui::run_field_menu_command(button,this,command);
  });
  return button;
}

void ObjectTypePropertiesPanel::recording_toggle(QBoxLayout* layout,QString label,std::string property) {
  auto* field=new MixedStateCheckBox(std::move(label)); field->setTristate(true);
  field->setObjectName(QStringLiteral("Object_")+QString::fromStdString(property));
  field->setAccessibleName(field->text()); bind_check_default(field,true);
  auto* key=authored_property_key(editor_,property,changed_,failed_,field,field);
  connect(field,&QCheckBox::checkStateChanged,this,[this,property](Qt::CheckState state) {
    if (!refreshing_ && state!=Qt::PartiallyChecked)
      recording_result(editor_.properties.set_properties({{property,state==Qt::Checked}},"Set Cursor Cleanup"));
  });
  layout->addWidget(field); recording_toggles_.push_back({std::move(property),field,key});
}

void ObjectTypePropertiesPanel::setup_recording_controls(QBoxLayout* parent) {
  auto* content=new QWidget;
  auto* layout=new QVBoxLayout(content); layout->setContentsMargins(0,0,0,0);
  parent->addWidget(new CollapsibleAttributeSection(QStringLiteral("Recorded Cursor"),content));
  recording_toggle(layout,QStringLiteral("Cleanup Enabled"),"recording.cleanup.enabled");
  recording_summary_=new QLabel; recording_summary_->setObjectName(QStringLiteral("RecordingCleanupSummary"));
  recording_summary_->setWordWrap(true); layout->addWidget(recording_summary_);
  auto* range=new QHBoxLayout; layout->addLayout(range);
  recording_button(range,QStringLiteral("Whole Clip"),QStringLiteral("RecordingWholeClip"),[this] {
    recording_result(editor_.images.edit_recording_cleanup(core::RecordingCleanupEdit::whole_clip));
  });
  recording_range_=recording_button(range,QStringLiteral("Timeline Range"),QStringLiteral("RecordingUseRange"),[this] {
    recording_result(editor_.images.edit_recording_cleanup(core::RecordingCleanupEdit::timeline_range));
  });
  auto* pins=new QHBoxLayout; layout->addLayout(pins);
  recording_button(pins,QStringLiteral("Toggle Playhead Pin"),QStringLiteral("RecordingPinPlayhead"),[this] {
    recording_result(editor_.images.edit_recording_cleanup(core::RecordingCleanupEdit::pin_playhead));
  });
  recording_button(pins,QStringLiteral("Clear Pins"),QStringLiteral("RecordingClearPins"),[this] {
    recording_result(editor_.images.edit_recording_cleanup(core::RecordingCleanupEdit::clear_pins));
  });
  auto* add=new QHBoxLayout; layout->addLayout(add);
  recording_button(add,QStringLiteral("Add Jitter Removal"),QStringLiteral("RecordingAddJitter"),[this] {
    recording_result(editor_.images.edit_recording_cleanup(core::RecordingCleanupEdit::add_jitter));
  });
  recording_button(add,QStringLiteral("Add Smoothing"),QStringLiteral("RecordingAddSmooth"),[this] {
    recording_result(editor_.images.edit_recording_cleanup(core::RecordingCleanupEdit::add_smooth));
  });
  auto* actions=new QHBoxLayout; layout->addLayout(actions);
  recording_button(actions,QStringLiteral("Reverse Order"),QStringLiteral("RecordingReverseOrder"),[this] {
    recording_result(editor_.images.edit_recording_cleanup(core::RecordingCleanupEdit::reverse));
  });
  recording_button(actions,QStringLiteral("Restore Raw"),QStringLiteral("RecordingRestoreRaw"),[this] {
    recording_result(editor_.images.edit_recording_cleanup(core::RecordingCleanupEdit::reset));
  });
  recording_stack_=new QVBoxLayout; layout->addLayout(recording_stack_);
  for (int i=0;i<2;++i) {
    const auto kind=i==0 ? core::RecordingCleanupKind::jitter : core::RecordingCleanupKind::smooth;
    const std::string prefix=i==0 ? "recording.jitter." : "recording.smooth.";
    if (!supports(prefix+"enabled")) continue;
    auto* operation=new QWidget; auto* column=new QVBoxLayout(operation); column->setContentsMargins(0,0,0,0);
    recording_toggle(column,i==0 ? QStringLiteral("Remove Jitter") : QStringLiteral("Smooth Motion"),prefix+"enabled");
    for (const auto& spec:core::recording_cleanup_numbers) if (spec.operation==kind)
      add_number(column,QString::fromUtf8(spec.label.data(),spec.label.size()),spec.property,spec.initial,spec.low);
    auto* buttons=new QHBoxLayout; column->addLayout(buttons);
    recording_button(buttons,QStringLiteral("Reset"),QString::fromStdString(prefix+"reset"),[this,kind,prefix] {
      std::vector<core::PropertyEdit> edits{{prefix+"enabled",true}};
      for (const auto& spec:core::recording_cleanup_numbers) if (spec.operation==kind) edits.push_back({std::string(spec.property),spec.initial});
      recording_result(editor_.properties.set_properties(edits,"Reset Cursor Cleanup Operation"));
    });
    recording_button(buttons,QStringLiteral("Delete"),QString::fromStdString(prefix+"delete"),[this,i] {
      recording_result(editor_.images.edit_recording_cleanup(i==0 ? core::RecordingCleanupEdit::remove_jitter : core::RecordingCleanupEdit::remove_smooth));
    });
    recording_operations_[i]=operation; recording_stack_->addWidget(operation);
  }
}

std::size_t ObjectTypePropertiesPanel::refresh_recording_controls(const std::vector<core::PropertyDescriptor>& descriptors) {
  if (!recording_stack_) return 0;
  for (auto& toggle:recording_toggles_) {
    const auto descriptor=std::ranges::find(descriptors,toggle.property,&core::PropertyDescriptor::id);
    const QSignalBlocker block(toggle.field);
    toggle.field->setEnabled(descriptor!=descriptors.end());
    if (descriptor!=descriptors.end()) toggle.field->setCheckState(descriptor->mixed ? Qt::PartiallyChecked :
        std::get<bool>(*descriptor->common_value) ? Qt::Checked : Qt::Unchecked);
    toggle.key->refresh();
  }
  const core::RecordingCleanup* first{}; bool mixed=false;
  for (const auto& id:editor_.session.inspected_selection().ordered) {
    const auto* group=editor_.session.document().find_group(id);
    if (!group || !group->recording || group->recording->kind!=core::RecordingOverlayKind::cursor) continue;
    const auto& c=group->recording->cleanup;
    if (!first) first=&c; else mixed |= c.order!=first->order || c.range!=first->range || c.pins!=first->pins;
  }
  if (first) {
    if (recording_order_!=first->order) {
      recording_order_=first->order; int index=0;
      for (auto kind:recording_order_) if (auto* row=recording_operations_[kind==core::RecordingCleanupKind::jitter ? 0 : 1]) recording_stack_->insertWidget(index++,row);
    }
    const auto range=first->range ? QStringLiteral("Source %1–%2 s").arg(first->range->first,0,'f',3).arg(first->range->last,0,'f',3) : QStringLiteral("Whole clip");
    recording_summary_->setText(mixed ? QStringLiteral("Mixed ranges, pins or operation order") :
        QStringLiteral("%1 · %2 pins\nRaw: gray · Clean: cyan · Events: orange\nPath preview: 8 s around playhead").arg(range).arg(first->pins.size()));
  }
  recording_range_->setEnabled(editor_.motion.motion_path_range().has_value());
  return recording_toggles_.size();
}

void TransformAttributesControls::add_number(
    QVBoxLayout* layout, QString label, std::string_view id,
    double default_value) {
  const bool scale = id == core::kTransformScaleX || id == core::kTransformScaleY || id == "transform.scale.z" ||
      (id.starts_with(core::kTransformPrefix) &&
       (id.ends_with(".scale.x") || id.ends_with(".scale.y")));
  // Generated transform prefixes are not in the catalog; they follow the base fields.
  const auto* definition = core::find_property_definition(id);
  auto* numeric = vecto::ui::make_numeric_field(label, default_value, {.object_name=QString::fromStdString(std::string(id)),
      .accessible_name=QString::fromStdString(std::string(id)),
      .minimum=definition ? definition->minimum : -1000000.0, .maximum=definition ? definition->maximum : 1000000.0,
      .decimals=definition ? definition->decimals : 3, .step=definition ? definition->step : scale ? 0.01 : 1.0}, nullptr);
  auto* field = numeric->editor();
  field->installEventFilter(this);
  field->setEditingCanceledCallback([this] { cancel(); });
  connect(field, &QDoubleSpinBox::valueChanged, this,
          [this, property = std::string(id)](double value) {
    if (refreshing_) return;
    if (!editor_.session.transaction_active() &&
        !editor_.session.begin_transaction("Transform Attributes").ok) return;
    const auto result = editor_.properties.stream_properties({{property, value}});
    if (!result.ok) {
      failed_(QString::fromStdString(result.message));
      cancel();
    } else {
      preview_();
    }
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { commit(); });
  auto* key = authored_property_key(editor_, std::string(id), changed_, failed_,
                                     field, numeric);
  numeric->setLeadingWidget(key);
  fields_.push_back({std::string(id), numeric, key});
  layout->addWidget(numeric);
}

}  // namespace vecto::ui::windows
