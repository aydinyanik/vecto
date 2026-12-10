#include "generate_controls.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/puzzle_properties.hpp"

namespace vecto::ui::windows {

GenerateControls::GenerateControls(core::EditorServices& editor, std::function<void()> changed,
                 std::function<void()> preview, std::function<void(QString)> failed,
                 QWidget* parent)
  : QScrollArea(parent), editor_(editor), changed_(std::move(changed)),
      preview_(std::move(preview)), failed_(std::move(failed)) {
  setFrameShape(QFrame::NoFrame);
  setWidgetResizable(true);
  body_ = new QWidget;
  form_ = new QFormLayout(body_);
  form_->setContentsMargins(4, 4, 4, 4);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form_->setAlignment(Qt::AlignTop);
  form_->setSizeConstraint(QLayout::SetMinimumSize);
  setWidget(body_);
}

void GenerateControls::set_output_page(bool output) { output_page_ = output; }
void GenerateControls::set_fluid_page(bool fluid) { fluid_page_ = fluid; }

void GenerateControls::set_object_picker(std::function<std::optional<core::Uuid>(QPoint)> picker) { object_at_ = std::move(picker); }

void GenerateControls::set_image_trace_preview_changed(std::function<void(bool)> changed) { image_trace_preview_changed_ = std::move(changed); }

void GenerateControls::refresh() {
  if ((color_edit_ || numeric_edit_) && editor_.session.transaction_active()) return;
  // History/navigation may have completed a transaction outside this panel.
  color_edit_.release();
  numeric_edit_.release();
  static constexpr std::array<std::string_view, 2> output_prefixes{core::kGeneratedOutputPrefix, "output."};
  auto descriptors = editor_.properties.common_properties({},
      output_page_ ? std::span<const std::string_view>{output_prefixes} : core::generate_inspector_prefixes());
  const auto* selected = editor_.session.inspected_selection().primary
      ? editor_.session.document().find_generate_modifier(*editor_.session.inspected_selection().primary)
      : nullptr;
  const bool automata_selected = std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
    const auto* generate = editor_.session.document().find_generate_modifier(id);
    return generate && generate->kind == core::GenerateModifierKind::automata;
  });
  const bool dedicated_connect_generator = automata_selected || (selected &&
       (selected->kind == core::GenerateModifierKind::particle_system || selected->kind == core::GenerateModifierKind::maze || selected->kind == core::GenerateModifierKind::maze_solution || selected->kind == core::GenerateModifierKind::connect_nearest ||
       selected->kind == core::GenerateModifierKind::point_loom ||
       selected->kind == core::GenerateModifierKind::morph || selected->kind == core::GenerateModifierKind::trail ||
       selected->kind == core::GenerateModifierKind::knife ||
          selected->kind == core::GenerateModifierKind::image_trace || selected->kind == core::GenerateModifierKind::packing || selected->kind == core::GenerateModifierKind::circle_packing || selected->kind == core::GenerateModifierKind::halftone ||
          selected->kind == core::GenerateModifierKind::puzzle ||
          selected->kind == core::GenerateModifierKind::speed_lines || selected->kind == core::GenerateModifierKind::repeat ||
          selected->kind == core::GenerateModifierKind::repeat_step ||
          selected->kind == core::GenerateModifierKind::transform ||
           core::is_growth_kind(selected->kind)));
  const auto units = std::ranges::find(descriptors, "trim.units", &core::PropertyDescriptor::id);
  const bool trim = !output_page_ && units != descriptors.end();
  const bool mixed_units = trim && units->mixed;
  const bool distance = trim && units->common_value && std::get<std::string>(*units->common_value) == "distance";
  const bool growth_curves = std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
    const auto* generate = editor_.session.document().find_generate_modifier(id);
    return generate && core::is_growth_kind(generate->kind) && growth_has_curve_inputs(editor_.session.document(), *generate);
  });
  // Friction and grain controls belong to Granular tags only, foam to liquids.
  const bool granular = fluid_page_ && selected_granular();
  const bool liquid = fluid_page_ && std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
    const auto* fluid = editor_.session.document().physics.fluid(id);
    return fluid && fluid->material == core::FluidMaterial::liquid;
  });
  // Close Curve only applies while every inspected Loom shows Pivots: the other
  // Connection modes make two-point strands that have nothing to close.
  const auto connection = std::ranges::find(descriptors, core::kLoomConnection, &core::PropertyDescriptor::id);
  const bool loom_pivots = connection != descriptors.end() && !connection->mixed && connection->common_value &&
      std::get<std::string>(*connection->common_value) == "pivots";
  // Data Gradient tuning only matters while the tags record that data.
  const auto record = std::ranges::find(descriptors, "fluid.record_data", &core::PropertyDescriptor::id);
  const bool data_off = fluid_page_ && record != descriptors.end() && !record->mixed && record->common_value &&
      std::holds_alternative<bool>(*record->common_value) && !std::get<bool>(*record->common_value);
  const auto data_property = [](std::string_view id) {
    return id == "fluid.foam_speed" || id == "fluid.foam_lifetime" || id.starts_with("fluid.data_");
  };
  // Puzzle rows its current modes do not use stay authored but hidden.
  const auto puzzle_hidden = [&](std::string_view id) {
    if (!id.starts_with("puzzle.")) return false;
    return std::ranges::none_of(editor_.session.inspected_selection().ordered, [&](const auto& node) {
      const auto* generate = editor_.session.displayed_document().find_generate_modifier(node);
      return generate && generate->kind == core::GenerateModifierKind::puzzle &&
          core::puzzle_property_active(generate->puzzle, id);
    });
  };
  std::erase_if(descriptors, [&](const auto& descriptor) {
    if(fluid_page_)return !descriptor.id.starts_with("fluid.") || (!granular && core::granular_fluid_property(descriptor.id)) ||
        (!liquid && core::liquid_fluid_property(descriptor.id)) || (data_off && data_property(descriptor.id));
    if(descriptor.id.starts_with("fluid."))return true;
    if (descriptor.id.starts_with(core::kGeneratedOutputPrefix) || descriptor.id == core::kGeometryOutput) return !output_page_;
    if (output_page_) return true;
    if (automata_selected && (descriptor.id == core::kGenerateDrawOrder || descriptor.id == core::kGenerateDrawOrderSeed))
      return true;
    if (descriptor.id == "growth.sample_spacing") return !growth_curves;
    if (descriptor.id == core::kLoomClosed) return !loom_pivots;
    // The Shape Set list edits entries in its own slot.
    if (descriptor.id == core::kHalftoneShapesProperty) return true;
    if (puzzle_hidden(descriptor.id)) return true;
    if (trim && !mixed_units) {
      if (descriptor.id.starts_with("trim.distance_")) return !distance;
      if (descriptor.id == core::kTrimStart || descriptor.id == core::kTrimEnd ||
          descriptor.id == core::kTrimOffset || descriptor.id == "trim.speed") return distance;
    }
    return !core::generate_inspector_property(descriptor.id) ||
        (dedicated_connect_generator && descriptor.id == core::kGenerateKind);
  });
  const bool circle_packing = std::ranges::any_of(descriptors, [](const auto& d) { return d.id.starts_with("circle_packing."); });
  if (circle_packing) std::ranges::stable_sort(descriptors, [](const auto& a, const auto& b) { return circle_rank(a.id) < circle_rank(b.id); });
  if (selected && core::is_growth_kind(selected->kind))
    std::ranges::stable_sort(descriptors, [](const auto& a, const auto& b) {
      // Seed closes the Growth group, so every growth kind pairs its steps and rates alike.
      return std::pair{growth_section_rank(a.id), a.id == "growth.seed"} <
             std::pair{growth_section_rank(b.id), b.id == "growth.seed"};
    });
  if (trim) {
    static constexpr std::array<std::string_view, 18> order{
        "trim.units", core::kTrimConnectedNetwork, "trim.iterations", core::kTrimDistribution,
        core::kTrimStart, "trim.distance_start", "trim.start_variation",
        core::kTrimEnd, "trim.distance_end", "trim.end_variation",
        core::kTrimOffset, "trim.distance_offset", "trim.offset_variation",
        "trim.speed", "trim.distance_speed", "trim.speed_variation", "trim.seed", "trim.reverse"};
    const auto rank = [&](const auto& descriptor) {
      return descriptor.id.starts_with("trim.")
          ? 1 + std::distance(order.begin(), std::ranges::find(order, descriptor.id)) : 0;
    };
    std::ranges::stable_sort(descriptors, [&](const auto& a, const auto& b) { return rank(a) < rank(b); });
  }
  if (output_page_ && editor_.session.inspected_selection().primary)
    for (auto& descriptor : descriptors)
      for (const auto& output : core::object_selection_outputs(editor_.session.displayed_document(), *editor_.session.inspected_selection().primary))
        if (descriptor.id == core::generated_selection_property(output.key)) descriptor.label = output.name;
  // Refresh sampled values in place. Rebuilding keyed numeric rows on every
  // frame queues widgets, bindings and layouts throughout a timeline scrub.
  if (refresh_.update(editor_, descriptors, halftone_structure(), true, true)) {
    for (auto* widget : body_->findChildren<QWidget*>(QStringLiteral("animationFieldBinding")))
      if (auto* binding = dynamic_cast<AnimationKeyButton*>(widget)) binding->refresh();
    refresh_growth_output_state(descriptors);
    refresh_flow_noise_state(descriptors);
    refresh_circle_visibility(descriptors);
    refresh_trail_visibility(descriptors);
    refresh_speed_lines_visibility(descriptors);
    refresh_halftone_visibility(descriptors);
    refresh_groups();
    if (trim_tabs_) trim_tabs_->refresh();
    if (particle_roles_) particle_roles_->refresh();
    refresh_image_trace_statistics();
    return;
  }
  const std::pair scroll{horizontalScrollBar()->value(), verticalScrollBar()->value()};
  if (trim_tabs_) trim_tab_index_ = trim_tabs_->currentIndex();
  trim_tabs_ = nullptr;
  particle_roles_ = nullptr;
  flow_noise_ = nullptr;
  flow_noise_remap_ = nullptr;
  image_trace_statistics_ = nullptr;
  for (auto* widget : body_->findChildren<QWidget*>())
    if (auto* section = dynamic_cast<CollapsibleAttributeSection*>(widget)) {
      const auto saved = std::ranges::find(folds_, section->sectionKey(), &std::pair<QString, bool>::first);
      if (saved != folds_.end()) saved->second = section->expanded();
      else folds_.emplace_back(section->sectionKey(), section->expanded());
    }
  while (auto* item = form_->takeAt(0)) {
    if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
    delete item;
  }
  color_fields_.clear();
  offset_sliders_.clear();
  placed_rows_.clear();
  placed_groups_.clear();
  circle_rows_.clear(); circle_sources_ = nullptr;
  speed_lines_rows_.clear();
  if (circle_packing) { build_circle_controls(descriptors); restore_scroll(scroll); return; }
  if (!output_page_ && !fluid_page_ &&
      std::ranges::any_of(descriptors, [](const auto& d) { return d.id == "speed_lines.layout"; })) {
    build_speed_lines_controls(descriptors); restore_scroll(scroll); return;
  }
  if (fluid_page_) { build_fluid_controls(descriptors); restore_scroll(scroll); return; }
  if (!output_page_ && !fluid_page_ && std::ranges::any_of(descriptors, [](const auto& d) { return d.id.starts_with("particle."); })) {
    particle_roles_ = new ParticleAuthoringControls(editor_, changed_, preview_, failed_, object_at_, body_);
    form_->addRow(particle_roles_); particle_roles_->refresh();
  }
  if (output_page_) add_section(QStringLiteral("Selection Sets"), QStringLiteral("output.selection_sets.heading"));
  // A uniform selection of a laid-out kind uses its groups; mixed kinds keep one list.
  const auto kind = selected_kind();
  const bool uniform = kind && std::ranges::all_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
    const auto* generate = editor_.session.document().find_generate_modifier(id);
    return !generate || generate->kind == *kind;
  });
  if (const auto* layout = !output_page_ && uniform ? find_generate_inspector_layout(*kind) : nullptr)
    build_sectioned_controls(*layout, descriptors, trim);
  else {
    std::string_view growth_section;
    for (std::size_t i = 0; i < descriptors.size(); ++i) {
      const auto& descriptor = descriptors[i];
      if (output_page_ && descriptor.id == core::kGeometryOutput)
        add_section(QStringLiteral("Geometry"), QStringLiteral("output.geometry.heading"));
      const auto section = core::growth_property_section(descriptor.id);
      if (!section.empty() && section != growth_section) {
        growth_section = section;
        add_section(QString::fromUtf8(section.data(), section.size()),
            QStringLiteral("growth.section.") + QString::fromUtf8(section.data(), section.size()));
      }
      // Consecutive growth numbers of one section share a row.
      if (!section.empty() && descriptor.type == core::PropertyType::number && i + 1 < descriptors.size() &&
          descriptors[i + 1].type == core::PropertyType::number &&
          core::growth_property_section(descriptors[i + 1].id) == section) {
        place_pair(descriptor, descriptors[++i]);
        continue;
      }
      const auto row = form_->rowCount();
      add_control(descriptor);
      if (flow_noise_property(descriptor.id) || descriptor.id.starts_with("trail."))
        placed_rows_.push_back({form_, row, descriptor.id});
    }
  }
  if (!image_trace_statistics_ && std::ranges::any_of(descriptors, [](const auto& d) { return d.id == "image_trace.mode"; }))
    add_image_trace_preview();
  if (!flow_noise_ && std::ranges::any_of(descriptors, [](const auto& d) { return d.id == core::kFlowNoiseEnabled; })) {
    flow_noise_ = new NodeNoiseControls(editor_, changed_, preview_, failed_, body_);
    form_->addRow(flow_noise_);
    flow_noise_remap_ = new NodeProfileTabs(editor_, {{"flow-noise-remap", QStringLiteral("Noise Remap"),
        QStringLiteral("X: noise value (−1 to 1). Y: remapped noise value (−1 to 1). Double-click to add a point.")}},
        QStringLiteral("FlowNoiseRemapTabs"), changed_, failed_, body_, preview_);
    form_->addRow(flow_noise_remap_);
  }
  refresh_growth_output_state(descriptors);
  refresh_flow_noise_state(descriptors);
  refresh_trail_visibility(descriptors);
  refresh_halftone_visibility(descriptors);
  if (!trim_tabs_) add_generator_profiles(descriptors, trim);
  refresh_groups();
  if (particle_roles_ && std::ranges::none_of(placed_rows_, [](const auto& row) {
        return flow_noise_property(row.first) || row.first.starts_with("trail.");
      }))
    ParticleAuthoringControls::pack_direction_controls(*form_, *body_);
  restore_scroll(scroll);
}

void GenerateControls::restore_scroll(std::pair<int, int> scroll) {
  // Retiring focused fields can scroll the page. Settle the rebuilt form's
  // range before restoring the viewport (setValue clamps when rows shrink).
  body_->layout()->activate();
  horizontalScrollBar()->setValue(scroll.first);
  verticalScrollBar()->setValue(scroll.second);
}

int GenerateControls::slider_value(const QSlider& slider, double value) {
  return qRound(std::clamp(value * 10.0, static_cast<double>(slider.minimum()),
      static_cast<double>(slider.maximum())));
}

void GenerateControls::refresh_growth_output_state(const std::vector<core::PropertyDescriptor>& descriptors) {
  const auto toggle = std::ranges::find(descriptors, "growth.optimize_output", &core::PropertyDescriptor::id);
  if (toggle == descriptors.end()) return;
  const bool active = toggle->mixed || !toggle->common_value || std::get<bool>(*toggle->common_value);
  for (auto* widget : body_->findChildren<QWidget*>())
    if (widget->objectName() == QStringLiteral("GenerateField_growth.fuse_distance") ||
        widget->objectName() == QStringLiteral("GenerateField_growth.simplify_error")) widget->setEnabled(active);
}

void GenerateControls::add_section(const QString& text, const QString& name) {
  auto* title = new AttributeGroupTitle(text, body_);
  title->setObjectName(name);
  form_->addRow(title);
}

bool GenerateControls::selected_granular() const {
  return std::ranges::any_of(editor_.session.inspected_selection().ordered, [&](const auto& id) {
    const auto* fluid = editor_.session.document().physics.fluid(id);
    return fluid && fluid->material == core::FluidMaterial::granular;
  });
}
std::optional<core::GenerateModifierKind> GenerateControls::selected_kind() const {
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (const auto* generate = editor_.session.document().find_generate_modifier(id)) return generate->kind;
  return std::nullopt;
}

void GenerateControls::finish(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void GenerateControls::finish_number_edit() { numeric_edit_.commit(); }

void GenerateControls::cancel_number_edit() { numeric_edit_.cancel(); }

AuthoredControlBinding GenerateControls::trim_binding(const core::PropertyDescriptor& descriptor) {
  return {.animatable = descriptor.animatable, .addresses = [this, id = descriptor.id] {
    std::vector<core::AnimationPropertyAddress> addresses;
    for (const auto& owner : editor_.properties.animation_property_targets(id))
      if (core::animatable_property_type(editor_.session.document(), owner, id)) addresses.push_back({owner, id});
    return addresses;
  }, .property = descriptor.id};
}

void GenerateControls::decorate(QWidget* field, const core::PropertyDescriptor& descriptor) {
  if (qobject_cast<QDoubleSpinBox*>(field)) {
    if (descriptor.id == "image_trace.min_island_area")
      field->setToolTip(QStringLiteral("Discard islands smaller than this many native source pixels. 0 keeps all; 2 removes one-pixel islands. Holes within retained islands stay intact."));
    if (descriptor.id.starts_with("growth.")) field->setToolTip(growth_tooltip(descriptor.id));
    if (descriptor.id == core::kGridDepth)
      field->setToolTip(QStringLiteral("Maximum nested subdivision levels below each row/column cell."));
    if (descriptor.id == core::kGridMinCellSize)
      field->setToolTip(QStringLiteral("Minimum final child size in modifier-local units. Moving splits may temporarily create smaller cells."));
    if (descriptor.id == core::kGridDetail)
      field->setToolTip(QStringLiteral("Nested split probability: 0 keeps base cells, 1 subdivides to the limits. Whole Cells also refines rejected boundary cells. Fields sample each candidate cell."));
    if (descriptor.id == core::kGridSplitBias)
      field->setToolTip(QStringLiteral("Nested cut variation: 0 bisects cells; 1 allows seeded cuts from 25% to 75%. Fields move cuts without reseeding the tree."));
    if (descriptor.id == core::kGridSplitProgress)
      field->setToolTip(QStringLiteral("Nested split reveal: 0 collapses cuts to seeded parent edges; 1 reaches their target positions. Fields move each split locally, with children following their moving parent."));
    if (descriptor.id == core::kCrossCutGapSize)
      field->setToolTip(QStringLiteral("Total curve length removed around each crossing, in modifier-local units. "
          "With Trim by Gap, half this value is the clearance around the higher-priority curve. "
          "Fields sample locally on the lower-priority branch."));
    if (descriptor.id == core::kMorphProgress) {
      field->setToolTip(QStringLiteral("Morph through ordered source children. Fields modulate local Progress or mask the transition."));
    }
    if (descriptor.id == "halftone.row_offset") {
      field->setToolTip(QStringLiteral("Shift alternating rows by this percentage of Spacing. 50% is a half-cell stagger."));
    }
    if (descriptor.id == "halftone.spacing")
      field->setToolTip(QStringLiteral("Uniform horizontal and vertical pitch in generator-local units. Width and Height crop the grid without stretching it."));
    if (descriptor.id == core::kExtendFramesBack || descriptor.id == core::kExtendFramesForward)
      field->setToolTip(QStringLiteral("Sample upstream animation this many frames backward/forward. "
          "Both at 0 uses spatial stabilization only. Requires Stabilize; affects Natural, Soft and Arc."));
    if (descriptor.id == "trim.iterations")
      field->setToolTip(QStringLiteral("Repeat the same source curves. The Trim Count curve sets how many trims each iteration emits."));
    if (descriptor.id == core::kFlowNormalOffset)
      field->setToolTip(QStringLiteral("Shift the entire spread in modifier-local units. Negative moves inward, positive outward; "
          "closed-path winding does not change the direction. On open paths, positive uses the left normal. "
          "The slider covers ±1000; type larger distances directly."));
    if (descriptor.id == core::kFlowStrength)
      field->setToolTip(QStringLiteral("Maximum random distance from the source: ±Amplitude for Centered, "
          "−Amplitude to 0 for Inside, 0 to Amplitude for Outside. Also scales optional noise."));
    if (descriptor.id == core::kFlowSeed)
      field->setToolTip(QStringLiteral("Repeatable random spacing per contour and copy, and the optional noise pattern."));
    if (descriptor.id == "trim.start_variation" || descriptor.id == "trim.end_variation" || descriptor.id == "trim.offset_variation")
      field->setToolTip(QStringLiteral("Independent seeded ± variation per source, iteration and trim. "
          "Percentage mode uses the path range; Distance mode uses the authored End − Start distance."));
    if (descriptor.id == "trim.speed" || descriptor.id == "trim.distance_speed")
      field->setToolTip(QStringLiteral("Advance Path Offset per timeline second, measured from frame 0. "
          "The Speed curve scales this over iterations. Negative values travel backward."));
    if (descriptor.id == "trim.speed_variation")
      field->setToolTip(QStringLiteral("Independent seeded ± percentage of Speed for every source, iteration and trim."));
    return;
  }
  if (qobject_cast<QCheckBox*>(field)) {
    if (descriptor.id == core::kFlowNoiseEnabled)
      field->setToolTip(QStringLiteral("Add profiled noise to the offset copies. Disable for clean, randomly spaced contours."));
    if (descriptor.id == core::kTrimConnectedNetwork)
      field->setToolTip(QStringLiteral("Trim shared-anchor branches as one connected network. The first curve start is the root; "
          "Start/End follow distance to the farthest tip. Connections are cached. Closed contours and cyclic networks pass through."));
    if (descriptor.id == "trim.reverse")
      field->setToolTip(QStringLiteral("Reverse emitted curve order, including Gradient by Index, while retaining the same seeded trims."));
    if (descriptor.id == core::kCrossCutTrimByGap)
      field->setToolTip(QStringLiteral("Clip lower-priority curves within half the Gap Size of higher-priority curves, "
          "even before they cross. Keeps animated Trim endpoints from jumping at crossings. Fields control local clearance."));
    if (descriptor.id == core::kExtendStabilize)
      field->setToolTip(QStringLiteral("Average nearby bending for Natural, Soft and Arc while keeping the current "
          "endpoint, tangent and source curve. Natural uses a curvature-based continuation. "
          "Frames Back/Forward adds deterministic timeline sampling."));
    if (descriptor.id.starts_with("growth.")) field->setToolTip(growth_tooltip(descriptor.id));
  } else if (qobject_cast<QComboBox*>(field)) {
    if (descriptor.id == core::kGridOutput)
      field->setToolTip(QStringLiteral("Clipped preserves the source outline. Whole Cells keeps complete rectangular cells. "
          "Equal row/column spacing and zero Split Bias give squares. Open paths retain their clipped lines."));
    if (descriptor.id == core::kGridFit)
      field->setToolTip(QStringLiteral("Whole Cells: Fully Inside keeps cells contained by the filled shape, including holes. "
          "Center Inside tests the cell center. Bounding Box fits cells inside the source bounds, ignoring its outline and holes."));
    if (descriptor.id == core::kFlowAlignment)
      field->setToolTip(QStringLiteral("Place the random spread inside, on both sides, or outside the source, before Normal Path Offset. "
          "Open paths use the right, both, or left side respectively."));
    if (descriptor.id == "trim.units")
      field->setToolTip(QStringLiteral("Percentage uses normalized path positions (0–1). Distance uses arc length in "
          "modifier-local units, keeping segment lengths and speed consistent across differently sized contours."));
    if (descriptor.id == core::kLoomConnection)
      field->setToolTip(QStringLiteral("Match Point IDs, connect object pivots, or connect consecutive objects at "
          "the nearest live locations on their evaluated edges."));
  }
  if (descriptor.id.starts_with("trail.")) field->setToolTip(trail_tooltip(descriptor.id));
  if (descriptor.id.starts_with("maze.")) field->setToolTip(maze_tooltip(descriptor.id));
  if (descriptor.id.starts_with("repeat")) field->setToolTip(repeat_tooltip(descriptor.id));
  if (descriptor.id == "fluid.density")
    field->setToolTip(QStringLiteral("Liquid mass per document unit². Rigid Body density uses kg/m²: multiply this value by "
                                     "(units per metre)² to compare. At 100 units/m, 0.1 equals 1000 kg/m² (water), so a "
                                     "body sinks when its Density exceeds 1000 and floats below it."));
}

// The slider and scrub field share the ordinary numeric transaction/keying path.
void GenerateControls::add_offset_slider(const core::PropertyDescriptor& descriptor) {
  const QString label = QString::fromStdString(descriptor.label);
  auto* row = new QWidget(body_);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(6);
  auto* slider = new QSlider(Qt::Horizontal, row);
  slider->setObjectName(QStringLiteral("GenerateSlider_") + QString::fromStdString(descriptor.id));
  slider->setAccessibleName(label);
  slider->setRange(descriptor.id == core::kFlowNormalOffset ? -10000 : 0,
      descriptor.id == core::kFlowNormalOffset ? 10000 : 1000);
  slider->setSingleStep(10); slider->setPageStep(100);
  slider->setMinimumWidth(80);
  auto* numeric = rows_.number(descriptor, body_, {}, [slider](std::optional<double> value) {
    const QSignalBlocker blocker(slider);
    slider->setProperty("vectoMixed", !value);
    slider->setValue(slider_value(*slider, value.value_or(0)));
  });
  auto* field = numeric->editor();
  slider->setToolTip(field->toolTip());
  layout->addWidget(numeric, 1); layout->addWidget(slider, 1);
  connect(slider, &QSlider::valueChanged, this, [field, slider](int value) {
    field->setValue(value/10.0);
    if (!slider->isSliderDown()) Q_EMIT field->editingFinished();
  });
  connect(slider, &QSlider::sliderReleased, this, [field] { Q_EMIT field->editingFinished(); });
  connect(field, &QDoubleSpinBox::valueChanged, this, [slider](double value) {
    const QSignalBlocker block(slider);
    slider->setProperty("vectoMixed", false); slider->setValue(slider_value(*slider, value));
  });
  bind_property_reset(slider, [field = QPointer<ui::ScrubbableDoubleSpinBox>(field)] {
    if (field) Q_EMIT field->editingFinished();
    if (field) field->resetToDefault();
  });
  if (auto* binding = authored_property_key(editor_, descriptor.id, changed_, failed_, slider, row, descriptor.animatable))
    binding->setBeforeCommand([field = QPointer<ui::ScrubbableDoubleSpinBox>(field)] {
      if (field) Q_EMIT field->editingFinished();
    });
  slider->installEventFilter(this);
  offset_sliders_.emplace_back(slider, field);
  form_->addRow(row);
}

void GenerateControls::add_control(const core::PropertyDescriptor& descriptor) {
  if (add_halftone_control(descriptor)) return;
  if (descriptor.type == core::PropertyType::number) {
    if (descriptor.id == "halftone.row_offset" || descriptor.id == core::kFlowNormalOffset)
      add_offset_slider(descriptor);
    else form_->addRow(rows_.number(descriptor, body_));
    return;
  }
  if (descriptor.type == core::PropertyType::boolean) {
    rows_.add_boolean(*form_, descriptor);
    return;
  }
  if (descriptor.type == core::PropertyType::color) {
    add_color(descriptor);
    return;
  }
  if (halftone_reference(descriptor.id)) {
    const QString label = QString::fromStdString(descriptor.label);
    auto* field = new ObjectReferencePicker({[this, id = descriptor.id](auto reference) {
        finish(editor_.properties.set_properties({{id, reference ? reference->text() : std::string{}}}, "Edit Generator Reference"));
      }, [this](const auto& id) { return QString::fromStdString(std::string(editor_.session.document().name_of(id))); }, object_at_}, body_);
    field->setObjectName(QStringLiteral("Generate_") + QString::fromStdString(descriptor.id));
    field->setLabels(label, descriptor.id == "fluid.source" ? QStringLiteral("Tagged / nested points") : descriptor.id == "halftone.source" ? QStringLiteral("First child") : QStringLiteral("Unassigned"),
        QStringLiteral("Pick or drag an object from the canvas or Object Manager"), QStringLiteral("Clear reference"));
    refresh_.bind(descriptor.id, [this, field, id = descriptor.id] {
      refresh_reference(*field, *refresh_.property(id));
    });
    decorate(field, descriptor);
    auto* row = rows_.label(label, field, descriptor);
    for (auto* child : row->findChildren<QWidget*>())
      if (auto* key = dynamic_cast<AnimationKeyButton*>(child)) key->setBeforeCommand([this] { finish_number_edit(); });
    form_->addRow(row, field);
    return;
  }
  auto* field = rows_.choice(descriptor, body_);
  form_->addRow(rows_.label(QString::fromStdString(descriptor.label), field, descriptor), field);
}

bool GenerateControls::halftone_reference(std::string_view id) {
  return id == "particle.prototypes" || id == "fluid.source" || id == "halftone.source" ||
      id == "halftone.custom_shape" || id == "circle_packing.target" || id == "maze.cutters" ||
      id == "maze.solution_source" || id == core::kPuzzleOutlineShape || id == core::kPuzzleCutLines ||
      id == core::kPuzzleTabProfile;
}

void GenerateControls::refresh_reference(ObjectReferencePicker& field, const core::PropertyDescriptor& descriptor) {
  const auto value = descriptor.common_value ? std::get<std::string>(*descriptor.common_value) : std::string{};
  field.setReference(value.empty() ? std::nullopt : std::optional{core::Uuid{value}});
  field.setMixed(descriptor.mixed);
}

bool GenerateControls::eventFilter(QObject* object, QEvent* event) {
  for (const auto& [slider, field] : offset_sliders_) if (slider == object) {
    if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
      if (field) field->cancelEditing();
      slider->setSliderDown(false);
      return true;
    }
    if (event->type() == QEvent::FocusOut && !slider->isSliderDown()) finish_number_edit();
    break;
  }
  return QScrollArea::eventFilter(object, event);
}

// Related numbers share one row of shared scrub fields with their own labels and keys.
void GenerateControls::place_pair(const core::PropertyDescriptor& first, const core::PropertyDescriptor& second) {
  auto* pair = new QWidget(body_);
  auto* layout = new QHBoxLayout(pair);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(4);
  auto* a = rows_.number(first, pair);
  auto* b = rows_.number(second, pair);
  layout->addWidget(a, 1);
  layout->addWidget(b, 1);
  placed_rows_.push_back({form_, form_->rowCount(), first.id, second.id, a, b});
  form_->addRow(pair);
}

void GenerateControls::place_row(const core::PropertyDescriptor* first, const core::PropertyDescriptor* second) {
  // Booleans keep their labelled form rows; combined scrub/slider rows keep their full width.
  const auto pairable = [](const core::PropertyDescriptor* descriptor) {
    return descriptor && descriptor->type == core::PropertyType::number &&
        descriptor->id != "halftone.row_offset" && descriptor->id != core::kFlowNormalOffset;
  };
  if (pairable(first) && pairable(second)) { place_pair(*first, *second); return; }
  for (const auto* descriptor : {first, second}) {
    if (!descriptor) continue;
    // Halftone Font Style adds its weight list and Italic button to the Font Family row.
    if (descriptor->id == "halftone.font_style") {
      add_control(*descriptor);
      continue;
    }
    placed_rows_.push_back({form_, form_->rowCount(), descriptor->id});
    add_control(*descriptor);
  }
}

void GenerateControls::build_sectioned_controls(const GenerateInspectorLayout& layout,
                                                const std::vector<core::PropertyDescriptor>& descriptors, bool trim) {
  auto* outer_body = body_;
  auto* outer_form = form_;
  const auto find = [&](std::string_view id) -> const core::PropertyDescriptor* {
    const auto found = std::ranges::find(descriptors, id, &core::PropertyDescriptor::id);
    return found == descriptors.end() ? nullptr : &*found;
  };
  const bool noise = find(core::kFlowNoiseEnabled) != nullptr;
  const auto slot = [&](std::string_view id) {
    if (id == kGenerateNoiseSlot || id == kGenerateNoiseRemapSlot) return noise;
    if (id == kGenerateTracePreviewSlot) return find("image_trace.mode") != nullptr;
    if (id == kGenerateHalftoneShapesSlot) return find("halftone.shape") != nullptr;
    return id == kGenerateProfilesSlot && (trim || find("halftone.channel") || find("trail.trace"));
  };
  // Slots place the editors the flat list appends; a later fallback adds any left out.
  const auto place_slot = [&](std::string_view id) {
    const auto row = form_->rowCount();
    if (id == kGenerateNoiseSlot) {
      flow_noise_ = new NodeNoiseControls(editor_, changed_, preview_, failed_, body_);
      form_->addRow(flow_noise_);
    } else if (id == kGenerateNoiseRemapSlot) {
      flow_noise_remap_ = new NodeProfileTabs(editor_, {{"flow-noise-remap", QStringLiteral("Noise Remap"),
          QStringLiteral("X: noise value (−1 to 1). Y: remapped noise value (−1 to 1). Double-click to add a point.")}},
          QStringLiteral("FlowNoiseRemapTabs"), changed_, failed_, body_, preview_);
      form_->addRow(flow_noise_remap_);
    } else if (id == kGenerateTracePreviewSlot) {
      add_image_trace_preview();
    } else if (id == kGenerateHalftoneShapesSlot) {
      add_halftone_shapes();
    } else {
      add_generator_profiles(descriptors, trim);
    }
    for (int index = row; index < form_->rowCount(); ++index) placed_rows_.push_back({form_, index, std::string(id)});
  };
  std::vector<std::string_view> placed;
  // The generator type choice stays above the groups.
  if (const auto* kind = find(core::kGenerateKind)) { place_row(kind, nullptr); placed.push_back(kind->id); }
  for (const auto& section : layout.sections) {
    const bool present = std::ranges::any_of(section.rows, [&](const auto& row) {
      return slot(row.first) || find(row.first) || (!row.second.empty() && find(row.second));
    });
    if (!present) continue;
    const QString title = QString::fromUtf8(section.title.data(), qsizetype(section.title.size()));
    PlacedGroup group{outer_form, outer_form->rowCount(), placed_rows_.size()};
    if (section.folded) {
      auto* fold = new CollapsibleAttributeSection(title, [this](QWidget* parent) {
        body_ = new QWidget(parent);
        form_ = new QFormLayout(body_);
        form_->setContentsMargins(0, 0, 0, 0);
        form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        return body_;
      }, outer_body);
      // Groups keep their content height; spare panel height stays below them.
      fold->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
      fold->setDefaultExpanded(false);
      if (const auto saved = std::ranges::find(folds_, title, &std::pair<QString, bool>::first); saved != folds_.end())
        fold->setExpanded(saved->second);
      outer_form->addRow(fold);
    } else {
      add_section(title, QStringLiteral("generate.section.") + title);
    }
    for (const auto& row : section.rows) {
      if (row.first.starts_with('@')) { if (slot(row.first)) place_slot(row.first); continue; }
      const auto* first = find(row.first);
      const auto* second = row.second.empty() ? nullptr : find(row.second);
      if (first) placed.push_back(first->id);
      if (second) placed.push_back(second->id);
      place_row(first, second);
    }
    group.end = placed_rows_.size();
    placed_groups_.push_back(group);
    body_ = outer_body;
    form_ = outer_form;
  }
  // Generator rows outside the table stay reachable below the groups.
  for (const auto& descriptor : descriptors)
    if (std::ranges::find(placed, descriptor.id) == placed.end()) place_row(&descriptor, nullptr);
}

void GenerateControls::apply_row_visibility(const std::function<std::optional<bool>(std::string_view)>& shown) {
  for (const auto& row : placed_rows_) {
    const auto first = shown(row.first);
    const auto second = row.second.empty() ? std::nullopt : shown(row.second);
    if (!first && !second) continue;
    if (!row.second_widget) { row.form->setRowVisible(row.row, first.value_or(true)); continue; }
    row.first_widget->setVisible(first.value_or(true));
    row.second_widget->setVisible(second.value_or(true));
    row.form->setRowVisible(row.row, first.value_or(true) || second.value_or(true));
  }
}

// A group title or fold shows while at least one of its rows does. New rows are
// not shown yet during a rebuild, so only explicitly hidden widgets count as hidden.
void GenerateControls::refresh_groups() {
  const auto shown = [](const QFormLayout& form, int row) {
    return std::ranges::any_of(std::array{QFormLayout::LabelRole, QFormLayout::FieldRole, QFormLayout::SpanningRole},
        [&](QFormLayout::ItemRole role) {
          const auto* item = form.itemAt(row, role);
          const auto* widget = item ? item->widget() : nullptr;
          return widget && !(widget->isHidden() && widget->testAttribute(Qt::WA_WState_ExplicitShowHide));
        });
  };
  for (const auto& group : placed_groups_) {
    bool visible = false;
    for (auto index = group.begin; index < group.end && !visible; ++index)
      visible = shown(*placed_rows_[index].form, placed_rows_[index].row);
    group.form->setRowVisible(group.row, visible);
  }
}

}  // namespace vecto::ui::windows
