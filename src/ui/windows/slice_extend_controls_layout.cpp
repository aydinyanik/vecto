#include "slice003_controls.hpp"

#include <QtWidgets/QFormLayout>

#include <initializer_list>
#include <span>

// Inspector layout of every deformer kind, including Slice Extend and Fit to Curve.
namespace vecto::ui::windows {
namespace {

QString deformer_title(core::DeformerKind kind) {
  using Kind = core::DeformerKind;
  static constexpr std::array<std::pair<Kind, const char*>, 21> titles{{
      {Kind::wave, "Wave"}, {Kind::twist, "Twist"}, {Kind::taper, "Taper"},
      {Kind::envelope, "Corners"}, {Kind::perspective, "Perspective"}, {Kind::grid_warp, "Grid"},
      {Kind::spline, "Path"}, {Kind::curl, "Curl"}, {Kind::bulge_pinch, "Radial Shape"},
      {Kind::rig_binding, "Binding"}, {Kind::circle_inversion, "Inversion"},
      {Kind::mobius, "Transformation"}, {Kind::julia, "Julia Field"}, {Kind::spirograph, "Rolling Path"},
      {Kind::stroke_width, "Width"}, {Kind::grid_snap, "Grid"}, {Kind::inflate, "Inflation"},
      {Kind::angle_snap, "Snapping"}, {Kind::slice_extend, "Cut / Extend"}, {Kind::fit_curve, "Boundary"}}};
  const auto found = std::ranges::find(titles, kind, &std::pair<Kind, const char*>::first);
  return QString::fromUtf8(found == titles.end() ? "Deformation" : found->second);
}

// Titles follow the selected kind without rebuilding the column.
void set_title(AttributeGroupTitle* title, const QString& text) {
  if (title->accessibleName() == text) return;
  title->setText(text.toUpper());
  title->setAccessibleName(text);
}

QVBoxLayout* section_column(CollapsibleAttributeSection* section) {
  return static_cast<QVBoxLayout*>(section->content()->layout());
}

QFormLayout* label_rows(QVBoxLayout* column) {
  auto* form = new QFormLayout;
  column->addLayout(form);
  form->setContentsMargins(0, 0, 0, 0);
  form->setVerticalSpacing(4);
  form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  return form;
}

bool shown(const QWidget* widget) { return widget && !widget->isHidden(); }

}  // namespace

CollapsibleAttributeSection* Slice003Controls::fold(QString title) {
  auto* section = new CollapsibleAttributeSection(std::move(title), [](QWidget* parent) {
    auto* body = new QWidget(parent);
    auto* column = new QVBoxLayout(body);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(4);
    return body;
  }, this);
  // Groups keep their content height; spare panel height stays below them.
  section->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  section->setDefaultExpanded(false);
  return section;
}

vecto::ui::NumericField* Slice003Controls::number_for(std::string_view id) const {
  const auto found = std::ranges::find_if(advanced_fields_, [&](const auto& entry) { return entry.first == id; });
  return found == advanced_fields_.end() ? nullptr : found->second;
}

// Every control already exists in its final parent; the column only orders them.
// Kind-specific rows hide with their properties, so a mixed selection stacks its
// kinds' rows without overlap.
void Slice003Controls::build_layout() {
  auto* column = new QVBoxLayout(this);
  column->setContentsMargins(0, 0, 0, 0);
  column->setSpacing(4);
  column->setSizeConstraint(QLayout::SetMinimumSize);
  column->setAlignment(Qt::AlignTop);
  const auto title = [&](const QString& text) {
    auto* group = new AttributeGroupTitle(text, this);
    column->addWidget(group);
    return group;
  };
  const auto row = [](QVBoxLayout* into, QWidget* first, QWidget* second = nullptr) {
    if (first) into->addWidget(first);
    if (second) into->addWidget(second);
    if (first && second) pair_property_rows(into, first, second);
  };
  const auto ids = [&](QVBoxLayout* into, std::string_view first, std::string_view second = {}) {
    row(into, number_for(first), second.empty() ? nullptr : number_for(second));
  };
  const auto pairs = [&](QVBoxLayout* into, std::span<const std::string_view> list) {
    for (std::size_t i = 0; i < list.size(); i += 2)
      ids(into, list[i], i + 1 < list.size() ? list[i + 1] : std::string_view{});
  };
  main_title_ = title(QStringLiteral("Deformation"));
  auto* references = label_rows(column);
  for (const auto& [label, field] : std::initializer_list<std::pair<QLabel*, QWidget*>>{
           {affects_label_, targets_}, {slice_cutters_label_, slice_cutters_},
           {fit_boundary_label_, fit_boundary_}, {spline_reference_label_, spline_reference_},
           {rail_reference_label_, rail_reference_}, {spline_fit_label_, spline_fit_},
           {spline_boundary_label_, spline_boundary_}})
    references->addRow(label, field);
  column->addWidget(space_mode_);
  auto* wave_rows = label_rows(column);
  wave_rows->addRow(wave_waveform_label_, wave_waveform_);
  wave_rows->addRow(wave_bias_label_, wave_bias_);
  row(column, axis_, mode_);
  rig_method_->setFixedHeight(30);  // Its label and choice use fixed internal geometry.
  for (auto* widget : std::initializer_list<QWidget*>{rig_method_, rig_bones_, strength_, amplitude_, amount_})
    column->addWidget(widget);
  row(column, frequency_, phase_);
  ids(column, core::kWaveSkew, core::kWaveRoundness);
  ids(column, core::kWaveFullness);
  column->addWidget(wave_whole_cycles_);
  column->addWidget(noise_direction_);
  column->addWidget(envelope_mode_);
  pairs(column, core::kEnvelopeCornerProperties);
  ids(column, core::kPerspectiveHorizontal, core::kPerspectiveVertical);
  ids(column, core::kWarpColumns, core::kWarpRows);
  ids(column, core::kNoiseStrength, core::kNoiseOffset);
  ids(column, core::kNoiseAngle, core::kNoiseIterations);
  ids(column, core::kSplineOffset, core::kSplineNormalOffset);
  ids(column, core::kCurlAmount, core::kCurlCoil);
  ids(column, core::kCurlOffset);
  ids(column, core::kRadialCenterX, core::kRadialCenterY);
  ids(column, core::kRadialRadius, core::kInversionStrength);
  pairs(column, std::span(core::kMobiusProperties).first(8));
  ids(column, core::kMobiusProperties[8]);
  pairs(column, core::kJuliaProperties);
  ids(column, core::kStrokeWidthScale);
  pairs(column, core::kGridSnapProperties);
  column->addWidget(grid_snap_fuse_);
  pairs(column, core::kInflateProperties);
  pairs(column, core::kAngleSnapProperties);
  pairs(column, core::kSpirographProperties);
  column->addWidget(spirograph_rotating_);
  column->addWidget(spirograph_alignment_);
  ids(column, core::kSliceExtendDistance);
  row(column, slice_symmetric_, slice_reverse_);
  ids(column, core::kFitCurveStrength, core::kFitCurvePreservation);
  ids(column, core::kFitCurveSmoothing, core::kFitCurveOffset);
  ids(column, core::kRigBindingInfluence);
  ids(column, core::kRigBindingStartWidth, core::kRigBindingEndWidth);
  rig_mesh_title_ = title(QStringLiteral("Mesh"));
  label_rows(column)->addRow(rig_mesh_label_, rig_mesh_mode_);
  ids(column, core::kRigMeshTriangles, core::kRigMeshExpansion);
  rig_solver_title_ = title(QStringLiteral("Solver"));
  label_rows(column)->addRow(rig_engine_label_, rig_engine_);
  ids(column, core::kRigMeshRefinement);
  column->addWidget(pinch_tabs_);
  row(column, spline_orient_, spline_reverse_);
  row(column, spline_stretch_, spline_baseline_);
  column->addWidget(curl_network_);
  column->addWidget(curl_distribution_);
  overlap_title_ = title(QStringLiteral("Overlap"));
  label_rows(column)->addRow(slice_overlap_label_, slice_overlap_);
  ids(column, core::kSliceExtendGap, core::kSliceExtendSoftLimit);
  range_title_ = title(QStringLiteral("Range"));
  row(column, start_, end_);
  row(column, curl_start_, curl_end_);
  row(column, curl_start_flip_, curl_end_flip_);
  noise_title_ = title(QStringLiteral("Noise"));
  column->addWidget(noise_controls_);
  remap_title_ = title(QStringLiteral("Remap"));
  column->addWidget(noise_remap_);
  profile_title_ = title(QStringLiteral("Profile"));
  column->addWidget(spirograph_tabs_);
  column->addWidget(spline_tabs_);
  auto* join = section_column(join_section_);
  ids(join, core::kSliceExtendBlendWidth);
  row(join, slice_smooth_, slice_ends_);
  auto* mush = section_column(mush_section_);
  mush->addWidget(rig_delta_mush_);
  ids(mush, core::kRigBindingMushAmount, core::kRigBindingMushRadius);
  auto* advanced = section_column(advanced_section_);
  ids(advanced, core::kInversionCenterLimit);
  ids(advanced, core::kMobiusPoleLimit);
  auto* cage = section_column(cage_section_);
  cage->addWidget(fit_auto_cage_);
  row(cage, width_, height_);
  for (auto* section : {join_section_, mush_section_, advanced_section_, cage_section_})
    column->addWidget(section);
}

// Applies the visibility rules that depend on other controls' current state,
// then shows only the groups with visible rows.
void Slice003Controls::refresh_layout(core::DeformerKind kind, bool uniform) {
  for (const auto& [label, field] : std::initializer_list<std::pair<QLabel*, QWidget*>>{
           {slice_cutters_label_, slice_cutters_}, {slice_overlap_label_, slice_overlap_},
           {fit_boundary_label_, fit_boundary_}, {spline_reference_label_, spline_reference_},
           {rail_reference_label_, rail_reference_}, {spline_fit_label_, spline_fit_},
           {spline_boundary_label_, spline_boundary_}, {rig_mesh_label_, rig_mesh_mode_},
           {wave_waveform_label_, wave_waveform_}, {wave_bias_label_, wave_bias_},
           {rig_engine_label_, rig_engine_}})
    label->setVisible(shown(field));
  // Refinement passes belong to the Rigid engine.
  if (shown(rig_engine_))
    if (auto* field = number_for(core::kRigMeshRefinement))
      field->setVisible(rig_engine_->currentData().toString() != QStringLiteral("flexible"));
  // Collision limits apply unless overlap is allowed.
  if (shown(slice_overlap_)) {
    const bool collisions = slice_overlap_->currentData().toString() != QStringLiteral("allow");
    for (const auto id : {core::kSliceExtendGap, core::kSliceExtendSoftLimit})
      if (auto* field = number_for(id)) field->setVisible(collisions);
  }
  // Fit to Curve owns the cage size unless another selected kind shares it.
  if (shown(fit_boundary_) && fit_owns_cage_) {
    const bool manual = fit_auto_cage_->checkState() != Qt::Checked;
    width_->setVisible(manual);
    height_->setVisible(manual);
  }
  // Profile editors keep their established working height.
  for (auto* tabs : {pinch_tabs_, spirograph_tabs_, spline_tabs_})
    if (shown(tabs)) tabs->setMinimumHeight(std::max(288, tabs->minimumSizeHint().height()));
  set_title(main_title_, uniform ? deformer_title(kind) : QStringLiteral("Deformation"));
  set_title(range_title_, uniform && kind == core::DeformerKind::curl ? QStringLiteral("Range / Ends")
                                                                        : QStringLiteral("Range"));
  const auto any = [](std::initializer_list<const QWidget*> widgets) {
    return std::ranges::any_of(widgets, shown);
  };
  overlap_title_->setVisible(shown(slice_overlap_));
  rig_mesh_title_->setVisible(shown(rig_mesh_mode_));
  rig_solver_title_->setVisible(shown(rig_engine_));
  range_title_->setVisible(any({start_, end_, curl_start_, curl_end_, curl_start_flip_, curl_end_flip_}));
  noise_title_->setVisible(shown(noise_controls_));
  remap_title_->setVisible(shown(noise_remap_));
  profile_title_->setVisible(any({spirograph_tabs_, spline_tabs_}));
  join_section_->setVisible(any({number_for(core::kSliceExtendBlendWidth), slice_smooth_, slice_ends_}));
  mush_section_->setVisible(any({rig_delta_mush_, number_for(core::kRigBindingMushAmount),
                                 number_for(core::kRigBindingMushRadius)}));
  advanced_section_->setVisible(any({number_for(core::kInversionCenterLimit), number_for(core::kMobiusPoleLimit)}));
  cage_section_->setVisible(any({width_, height_, fit_auto_cage_}));
}

}  // namespace vecto::ui::windows
