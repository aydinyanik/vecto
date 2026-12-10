#include "generate_controls.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/color_commands.hpp"

namespace vecto::ui::windows {

int GenerateControls::circle_rank(std::string_view id) {
  static constexpr std::array<std::string_view, 20> order{
      "circle_packing.target", "circle_packing.pattern", "circle_packing.layout", "circle_packing.sizes", "circle_packing.nesting_depth",
      "circle_packing.maximum_radius", "circle_packing.minimum_radius", "circle_packing.count",
      "circle_packing.source_mode", "circle_packing.source_seed", "circle_packing.fit", "circle_packing.orientation",
      "circle_packing.gap", "circle_packing.margin", "circle_packing.size_bias", "circle_packing.boundary_bias",
      "circle_packing.order", "generate.draw_order", "generate.draw_order_seed", "circle_packing.seed"};
  const auto found = std::ranges::find(order, id);
  return found == order.end() ? 0 : 1+static_cast<int>(found-order.begin());
}

QString GenerateControls::circle_tooltip(std::string_view id) {
  if (id == "circle_packing.target") return QStringLiteral("Closed vector curve or compound shape. Holes exclude circles. Without replacement children, circles inherit this source's fill and stroke. Source changes use discrete Step keys; clear unassigns the target.");
  if (id == "circle_packing.pattern") return QStringLiteral("Circle Packing fills the target with contact-packed circles. Nested Apollonian uses Descartes' tangent-circle construction in a circular frame fitted to the target bounds; the target and holes filter whole circles.");
  if (id == "circle_packing.nesting_depth") return QStringLiteral("0 creates an ordinary Apollonian gasket. Each further level keeps the enclosing circles and adds smaller gaskets inside them. A stroke on the source circles makes same-color nested boundaries visible. Lower Minimum Radius or increase Maximum Circles to reveal deeper levels. Radius Fields scale at fixed centers and can open gaps.");
  if (id == "circle_packing.layout") return QStringLiteral("Dense repacks when Fields change. Stable keeps centers and source identities, scaling within reserved circles for responsive animation. Gaps can open.");
  if (id == "circle_packing.maximum_radius" || id == "circle_packing.minimum_radius") return QStringLiteral("Radius in Circle Packer local units, before Field scaling. Minimum Radius also stops Apollonian refinement. In Fields, target Radius to scale from zero to the reserved radius.");
  if (id == "circle_packing.count") return QStringLiteral("Maximum number of circles; the curve, radii, and spacing may allow fewer.");
  if (id == "circle_packing.size_bias") return QStringLiteral("Negative favors smaller circles; positive favors larger circles. Large circles are placed first, then smaller circles fill gaps.");
  if (id == "circle_packing.boundary_bias") return QStringLiteral("Negative favors the interior; positive favors the boundary, including hole edges.");
  if (id == "circle_packing.fit") return QStringLiteral("Match Diameter fits the longest bounds dimension; corners may extend past the circle. Contain in Circle fits the bounds diagonal and preserves circle clearance. Scaling always preserves aspect ratio.");
  if (id == "circle_packing.source_mode") return QStringLiteral("Editable geometric children replace circles. Iterate follows child order; Random uses Source Seed; Size Bands maps children from smallest to largest circles.");
  if (id == "circle_packing.order") return QStringLiteral("Changes the member order for Step and Delete effectors without moving the packing or changing source identities. Effectors are applied after packing; position/scale changes can overlap.");
  if (id == "circle_packing.orientation") return QStringLiteral("Follow Boundary rotates replacements along the nearest outside or hole edge.");
  if (id == "circle_packing.seed") return QStringLiteral("Changes the contact layout, or the orientation of Apollonian seed arrangements. Also seeds Random reveal order and effector identities.");
  return {};
}

void GenerateControls::refresh_circle_visibility(const std::vector<core::PropertyDescriptor>& descriptors) {
  if (circle_rows_.empty()) return;
  const auto matches = [&](std::string_view id, std::string_view value) {
    const auto found = std::ranges::find(descriptors, id, &core::PropertyDescriptor::id);
    return found == descriptors.end() || found->mixed || !found->common_value ||
        std::get<std::string>(*found->common_value) == value;
  };
  std::size_t source_count = 0;
  const auto& document = editor_.session.displayed_document();
  std::function<bool(const core::Uuid&, const std::optional<core::Uuid>&)> geometry = [&](const auto& id, const auto& target) {
    if (target == id || document.find_field(id) || document.find_effector(id)) return false;
    if (document.find_path(id) || document.find_primitive(id) ||
        document.find_text(id) || document.find_instance(id) || document.find_boolean(id) || document.find_generate_modifier(id)) return true;
    const auto* children = document.children_of(id);
    return children && std::ranges::any_of(*children, [&](const auto& child) { return geometry(child, target); });
  };
  for (const auto& id : editor_.session.inspected_selection().ordered) if (const auto* generator = document.find_generate_modifier(id);
      generator && generator->kind == core::GenerateModifierKind::circle_packing) {
    const auto count = std::ranges::count_if(generator->children, [&](const auto& child) { return geometry(child, generator->circle_packing.target); });
    source_count = std::max(source_count, static_cast<std::size_t>(count));
  }
  if (circle_sources_) circle_sources_->setVisible(source_count > 0);
  const bool packing = matches("circle_packing.pattern", "packing");
  const bool apollonian = matches("circle_packing.pattern", "nested-apollonian");
  for (const auto& row : circle_rows_) {
    bool visible = true;
    if (row.property == "circle_packing.layout" || row.property == "circle_packing.sizes" ||
        row.property == "circle_packing.maximum_radius" || row.property == "circle_packing.gap" ||
        row.property == "circle_packing.boundary_bias") visible = packing;
    if (row.property == "circle_packing.nesting_depth") visible = apollonian;
    if (row.property == "circle_packing.minimum_radius") visible = apollonian || matches("circle_packing.sizes", "mixed");
    if (row.property == "circle_packing.size_bias") visible = packing && matches("circle_packing.sizes", "mixed");
    if (row.property == "circle_packing.source_mode") visible = source_count > 1;
    if (row.property == "circle_packing.source_seed") visible = source_count > 1 && matches("circle_packing.source_mode", "random");
    row.form->setRowVisible(row.row, visible);
  }
}

void GenerateControls::build_circle_controls(const std::vector<core::PropertyDescriptor>& descriptors) {
  auto* outer_body = body_;
  auto* outer_form = form_;
  int group = 0;
  add_section(QStringLiteral("Circles"), QStringLiteral("circle_packing.section.circles"));
  for (const auto& descriptor : descriptors) {
    const auto rank = circle_rank(descriptor.id);
    const int next = rank >= circle_rank("circle_packing.gap") ? 2 : rank >= circle_rank("circle_packing.source_mode") ? 1 : 0;
    if (next != group) {
      group = next;
      body_ = new QWidget(outer_body);
      form_ = new QFormLayout(body_);
      form_->setContentsMargins(0, 0, 0, 0);
      form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
      auto* section = new CollapsibleAttributeSection(group == 1 ? QStringLiteral("Replacement Shapes") : QStringLiteral("Spacing & Ordering"), body_, outer_body);
      if (group == 1) circle_sources_ = section;
      section->setDefaultExpanded(group == 1);
      outer_form->addRow(section);
    }
    const auto row = form_->rowCount();
    add_control(descriptor);
    circle_rows_.push_back({form_, row, descriptor.id});
    const auto tip = circle_tooltip(descriptor.id);
    if (!tip.isEmpty()) for (const auto role : {QFormLayout::LabelRole, QFormLayout::FieldRole, QFormLayout::SpanningRole})
      if (auto* item = form_->itemAt(row, role); item && item->widget()) item->widget()->setToolTip(tip);
  }
  body_ = outer_body; form_ = outer_form;
  refresh_circle_visibility(descriptors);
}

void GenerateControls::refresh_color(ColorFieldState& state, const core::PropertyDescriptor& descriptor) {
  state.mixed = descriptor.mixed;
  if (descriptor.common_value) state.field->setColor(std::get<core::Color>(*descriptor.common_value));
  state.field->setMixedColor(state.mixed);
}

void GenerateControls::finish_color_edit(const std::shared_ptr<ColorFieldState>& state, bool commit) {
  if (!color_edit_) return;
  if (commit) color_edit_.commit();
  else { color_edit_.cancel(); restore_color(*state); }
}

void GenerateControls::restore_color(ColorFieldState& state) {
  if (!state.field) return;
  state.field->setColor(state.before);
  state.mixed = state.before_mixed;
  state.field->setMixedColor(state.mixed);
}

void GenerateControls::preview_color(const std::shared_ptr<ColorFieldState>& state,
                   const std::string& id, core::Color color, bool sampled) {
  if (!color_edit_ || !editor_.session.transaction_active()) return;
  const auto result = sampled ? editor_.colors.stream_generated_color_rgb(id, color)
                              : editor_.properties.stream_properties({{id, color}});
  if (!color_edit_.check(result)) { restore_color(*state); return; }
  state->mixed = false;
  if (sampled) {
    // RGB may now agree while authored alpha still differs between owners.
    const auto values = editor_.properties.common_properties(id);
    const auto found = std::ranges::find(values, id, &core::PropertyDescriptor::id);
    if (found != values.end()) {
      state->mixed = found->mixed;
      if (found->common_value) color = std::get<core::Color>(*found->common_value);
    }
  }
  if (state->field) {
    state->field->setColor(color);
    state->field->setMixedColor(state->mixed);
  }
  preview_();
}

void GenerateControls::add_color(const core::PropertyDescriptor& descriptor) {
  const auto id = descriptor.id;
  const auto state = std::make_shared<ColorFieldState>();
  state->mixed = descriptor.mixed;
  auto* field = new CompactAppearanceColorControl(QString::fromStdString(descriptor.label), false,
    {[this, state] {
       if (!state->field || color_edit_ || editor_.session.transaction_active() ||
           !color_edit_.begin("Generated Color")) return false;
       state->before = state->field->color();
       state->before_mixed = state->mixed;
       return true;
     }, [this, id, state](core::Color color) {
       preview_color(state, id, color, false);
     }, [this, state] { finish_color_edit(state, true); },
     [this, state] { finish_color_edit(state, false); }, {}}, body_);
  state->field = field;
  color_fields_.push_back(state);
  field->configureExposure(editor_, [this, id] {
    std::vector<core::AnimationPropertyAddress> addresses;
    for (const auto& owner : editor_.properties.animation_property_targets(id))
      if (core::animatable_property_type(editor_.session.document(), owner, id) == core::AnimationValueType::color)
        addresses.push_back({owner, id});
    return addresses;
  }, preview_, failed_);
  field->setSamplePreview([this, id, state](core::Color color) {
    preview_color(state, id, color, true);
  });
  field->setObjectName(QStringLiteral("Generate_") + QString::fromStdString(id));
  field->setAccessibleName(QString::fromStdString(descriptor.label));
  if (const auto value = generate_default_value(id, selected_kind())) {
    field->setColor(std::get<core::Color>(*value));
    field->setDefaultValue(std::get<core::Color>(*value));
  }
  refresh_.bind_sampled([this, state, id] {
    if (const auto* property = refresh_.property(id)) refresh_color(*state, *property);
  });
  decorate(field, descriptor);
  form_->addRow(rows_.label(QString::fromStdString(descriptor.label), field, descriptor), field);
}

void GenerateControls::refresh_image_trace_statistics() {
  if (!image_trace_statistics_) return;
  const auto counts = image_trace_statistics(editor_.session.displayed_document(), editor_.frame.scene(),
      editor_.session.inspected_selection().ordered);
  image_trace_statistics_->setText(QStringLiteral("Colors: %1   Points: %2\nCurve segments: %3   Islands: %4")
      .arg(qulonglong(counts.colors)).arg(qulonglong(counts.points))
      .arg(qulonglong(counts.segments)).arg(qulonglong(counts.islands)));
}

void GenerateControls::add_image_trace_preview() {
  auto* toggle = new QCheckBox(QStringLiteral("Show Points && Handles"), body_);
  toggle->setObjectName(QStringLiteral("ImageTraceShowPointsHandles"));
  toggle->setToolTip(QStringLiteral("Preview the selected Image Trace curves' points and handles without converting them."));
  toggle->setChecked(show_image_trace_points_);
  connect(toggle, &QCheckBox::toggled, this, [this](bool checked) {
    show_image_trace_points_ = checked;
    if (image_trace_preview_changed_) image_trace_preview_changed_(checked);
  });
  form_->addRow(toggle);
  image_trace_statistics_ = new QLabel(body_);
  image_trace_statistics_->setObjectName(QStringLiteral("ImageTraceStatistics"));
  image_trace_statistics_->setAccessibleName(QStringLiteral("Image Trace statistics"));
  image_trace_statistics_->setWordWrap(true);
  image_trace_statistics_->setToolTip(QStringLiteral("Selected live output: distinct RGB colors (independent of opacity), anchor points (excluding handles), line and Bezier segments, and connected islands. Holes are part of their island."));
  form_->addRow(image_trace_statistics_);
  refresh_image_trace_statistics();
}

bool GenerateControls::flow_noise_property(std::string_view id) {
  return id == core::kFlowWarpDetail || id.starts_with("flow.profile.");
}

void GenerateControls::refresh_flow_noise_state(const std::vector<core::PropertyDescriptor>& descriptors) {
  const auto toggle = std::ranges::find(descriptors, core::kFlowNoiseEnabled, &core::PropertyDescriptor::id);
  const bool visible = toggle == descriptors.end() || toggle->mixed ||
      !toggle->common_value || std::get<bool>(*toggle->common_value);
  apply_row_visibility([&](std::string_view id) -> std::optional<bool> {
    if (flow_noise_property(id)) return visible;
    return std::nullopt;
  });
  if (flow_noise_) { flow_noise_->refresh(); flow_noise_->setVisible(visible); }
  if (flow_noise_remap_) { flow_noise_remap_->refresh(); if (!visible) flow_noise_remap_->setVisible(false); }
}

void GenerateControls::add_generator_profiles(const std::vector<core::PropertyDescriptor>& descriptors, bool trim) {
  if (output_page_) return;
  const auto has = [&](std::string_view id) { return std::ranges::any_of(descriptors, [&](const auto& d) { return d.id == id; }); };
  if (trim) {
    trim_tabs_ = new NodeProfileTabs(editor_, {
        {"trim-count", QStringLiteral("Trim Count"), QStringLiteral("X: first to last iteration (0–1). Y: trims per iteration (0–16), rounded to a whole count. Double-click to add a point.")},
        {"trim-length", QStringLiteral("Length"), QStringLiteral("X: first to last iteration (0–1). Y: multiplier for End − Start (0–1).")},
        {"trim-speed", QStringLiteral("Speed"), QStringLiteral("X: first to last iteration (0–1). Y: speed multiplier (0–1).")}},
        QStringLiteral("TrimProfileTabs"), changed_, failed_, body_, preview_);
  } else if (has("halftone.channel")) {
    trim_tabs_ = new NodeProfileTabs(editor_, {{"halftone-remap", QStringLiteral("Channel Remap"),
        QStringLiteral("X: sampled channel after inversion (0–1). Y: mark area (0–1). Sampled colors remain independent.")}},
        QStringLiteral("HalftoneProfileTabs"), changed_, failed_, body_, preview_);
  } else if (has("trail.trace")) {
    trim_tabs_ = new NodeProfileTabs(editor_, {
        {"trail-thickness", QStringLiteral("Thickness"), QStringLiteral("X: oldest tail (0) to newest head (1), by Distance or Age. Y: stroke-width multiplier (0–4). Double-click to add a point; Alt-click selected points to key them.")},
        {"trail-speed", QStringLiteral("Speed → Length"), QStringLiteral("Speed mode: X is speed / Reference Speed (0–1). Y × Reference Speed × Response gives length. A straight diagonal makes faster motion produce longer trails.")}},
        QStringLiteral("TrailProfileTabs"), changed_, failed_, body_, preview_);
  }
  if (trim_tabs_) {
    trim_tabs_->setCurrentIndex(std::min(trim_tab_index_, trim_tabs_->count() - 1));
    form_->addRow(trim_tabs_);
    trim_tabs_->refresh();
  }
}

void GenerateControls::refresh_trail_visibility(const std::vector<core::PropertyDescriptor>& descriptors) {
  apply_row_visibility([&](std::string_view id) -> std::optional<bool> {
    if (!id.starts_with("trail.")) return std::nullopt;
    return !hide_trail_property(id, descriptors);
  });
}

bool GenerateControls::hide_trail_property(std::string_view id, const std::vector<core::PropertyDescriptor>& descriptors) {
  if (!id.starts_with("trail.")) return false;
  const auto mode = std::ranges::find(descriptors, "trail.length_mode", &core::PropertyDescriptor::id);
  if (mode == descriptors.end() || mode->mixed || !mode->common_value) return false;
  const auto& value = std::get<std::string>(*mode->common_value);
  if (id == "trail.lifetime") return value != "time";
  if (id == "trail.distance") return value == "time";
  if (id == "trail.response" || id == "trail.reference_speed" || id == "trail.speed_smoothing" || id == "trail.limit_speed_distance")
    return value != "speed";
  return false;
}

QString GenerateControls::trail_tooltip(std::string_view id) {
  if (id == "trail.trace") return QStringLiteral("Trace each nested source object's Pivot or its evaluated Points. Each point has its own strand and world-space speed.");
  if (id == "trail.length_mode") return QStringLiteral("Time: last Lifetime seconds. Speed: faster motion makes a longer trail. Distance: cap the actual world-space curve length.");
  if (id == "trail.lifetime") return QStringLiteral("Maximum age in seconds; history starts at the timeline playback start. One sample is created per frame.");
  if (id == "trail.distance") return QStringLiteral("Maximum trail length in document units. In Speed mode, enable Limit Speed Distance to apply this cap.");
  if (id == "trail.response") return QStringLiteral("Speed-to-length duration in seconds. With the default remap, length = speed × Response.");
  if (id == "trail.reference_speed") return QStringLiteral("Speed in document units per second at the right edge of the Speed → Length remap. Faster values clamp to that edge.");
  if (id == "trail.speed_smoothing") return QStringLiteral("Speed response smoothing in seconds. Zero follows instantaneous speed.");
  if (id == "trail.retract_at_rest") return QStringLiteral("Remove the oldest end on every stopped frame, starting immediately, in all three length modes.");
  if (id == "trail.stop_threshold") return QStringLiteral("Treat world-space speeds at or below this value (units/second) as stopped. Applied independently to each point.");
  if (id == "trail.retraction_time") return QStringLiteral("Seconds from stopping until the remaining trail disappears.");
  if (id == "trail.teleport_distance") return QStringLiteral("Break a strand when its point travels farther than this distance in one frame. Zero disables teleport breaking.");
  if (id == "trail.smoothing") return QStringLiteral("Curve smoothing from 0 (frame-to-frame lines) to 1 (smooth). Historical frame samples are retained.");
  if (id == "trail.thickness") return QStringLiteral("Multiply the normal Stroke width and Thickness remap. Fields sample this multiplier spatially along the trail.");
  if (id == "trail.remap_by") return QStringLiteral("Choose distance along the strand or sample age for the Thickness remap's tail-to-head axis.");
  return QStringLiteral("Cap the speed-driven length using Max Distance.");
}

}  // namespace vecto::ui::windows
