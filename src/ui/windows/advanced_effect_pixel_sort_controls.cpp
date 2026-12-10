#include "advanced_effect_controls.hpp"

namespace vecto::ui::windows {
void AdvancedEffectControls::setup_pixel_sort(QVBoxLayout* root) {
  pixel_sort_ = new QWidget(this);
  pixel_sort_->setObjectName(QStringLiteral("PixelSortEffectControls"));
  auto* layout = new QVBoxLayout(pixel_sort_);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  // Shared group titles replace the former inset boxes; Sorting is the shared FX page title.
  const auto section = [&](const char* title) {
    auto* group = new QWidget(pixel_sort_);
    auto* contents = new QVBoxLayout(group); contents->setContentsMargins(0, 0, 0, 0); contents->setSpacing(5);
    if (title) contents->addWidget(new AttributeGroupTitle(QString::fromUtf8(title), group));
    layout->addWidget(group); return contents;
  };
  auto* sorting = section(nullptr);
  auto* intervals = section("Intervals");
  auto* analysis = section("Threshold & Analysis");
  auto* polar = section("Polar Pattern");
  pixel_sort_polar_ = polar->parentWidget();
  QVBoxLayout* sampling{};
  auto* diagnostics = new CollapsibleAttributeSection(QStringLiteral("Sampling & Preview"), [&](QWidget* parent) {
    auto* body = new QWidget(parent);
    sampling = new QVBoxLayout(body); sampling->setContentsMargins(0, 0, 0, 0); sampling->setSpacing(5);
    return body;
  }, pixel_sort_);
  diagnostics->setDefaultExpanded(false); layout->addWidget(diagnostics);
  const auto combo = [&]<class T>(QVBoxLayout* destination, const char* name, const char* label,
      T core::PixelSortSettings::* member, std::optional<T> core::PixelSortPatch::* patch,
      const QStringList& labels, const char* tip) {
    const auto property = std::string("pixel_sort.") + name;
    auto* control = new QComboBox(pixel_sort_);
    control->setObjectName(QString::fromStdString(property));
    control->setAccessibleName(QString::fromUtf8(label));
    control->setToolTip(QString::fromUtf8(tip)); control->addItems(labels);
    const auto apply = [this, patch](T value) {
      core::EffectProperties edit; edit.pixel_sort.emplace().*patch = value;
      const QPointer<AdvancedEffectControls> alive(this);
      apply_once(edit, "Set Pixel Sort"); if (alive) refresh_pixel_sort();
    };
    bind_property_default(control, core::PixelSortSettings{}.*member, apply);
    connect(control, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, apply](int index) {
      if (!refreshing_ && index >= 0) apply(static_cast<T>(index));
    });
    destination->addWidget(keyed(control, property, QString::fromUtf8(label)));
    pixel_sort_combo_refresh_.push_back([this, control, member] {
      const auto entries = selected_intents();
      const auto value = (entries.empty() ? effect_->pixel_sort : entries.front()->pixel_sort).*member;
      const bool mixed = std::ranges::any_of(entries, [&](const auto* e) { return e->pixel_sort.*member != value; });
      set_combo_mixed(*control, mixed, int(value));
    });
  };
  const QStringList metrics{"Luminosity", "Hue", "Saturation", "Detail Frequency", "Brightness", "Red", "Green", "Blue", "Alpha"};
  combo(sorting, "pattern", "Pattern", &core::PixelSortSettings::pattern, &core::PixelSortPatch::pattern,
      {"Linear", "Radial", "Circular"}, "Sort along parallel lines, outward rays, or concentric circles.");
  combo(sorting, "metric", "Sort By", &core::PixelSortSettings::metric, &core::PixelSortPatch::metric,
      metrics, "Order pixels by this channel. Only analysis uses derived values; the original HDR colors and alpha travel together.");
  combo(sorting, "direction", "Direction", &core::PixelSortSettings::direction, &core::PixelSortPatch::direction,
      {"Ascending", "Descending", "Alternating"}, "Ascending puts low values first. Alternating reverses every other scanline.");
  combo(analysis, "threshold_metric", "Threshold By", &core::PixelSortSettings::threshold_metric, &core::PixelSortPatch::threshold_metric,
      metrics, "Choose the channel that defines sortable regions independently of Sort By.");
  combo(sampling, "output", "Preview", &core::PixelSortSettings::output, &core::PixelSortPatch::output,
      {"Result", "Sort Values", "Threshold Mask", "Intervals"}, "Inspect analysis values, the sortable mask, or the interval boundaries.");
  pixel_sort_invert_ = new MixedStateCheckBox(QStringLiteral("Invert Threshold"), pixel_sort_);
  pixel_sort_invert_->setObjectName(QStringLiteral("pixel_sort.invert_threshold"));
  pixel_sort_invert_->setToolTip(QStringLiteral("Sort outside the threshold window instead of inside it."));
  const auto invert = [this](bool value) {
    core::EffectProperties edit; edit.pixel_sort.emplace().invert_threshold = value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit, "Invert Pixel Sort Threshold"); if (alive) refresh_pixel_sort();
  };
  bind_property_default(pixel_sort_invert_, false, invert);
  connect(pixel_sort_invert_, &QCheckBox::clicked, this, [this, invert](bool value) { if (!refreshing_) invert(value); });
  analysis->addWidget(keyed(pixel_sort_invert_, "pixel_sort.invert_threshold"));
#define PIXEL_SORT_NUMBER(TYPE, MEMBER, DEFAULT, LOW, HIGH, STEP, SCALE, NEUTRAL, SPATIAL, LABEL, TIP) \
  { const std::string name = #MEMBER; const auto property = std::string("pixel_sort.") + name; \
    auto* control = settings_number(pixel_sort_numbers_, &core::EffectEntry::pixel_sort, \
        &core::EffectProperties::pixel_sort, property, LABEL, &core::PixelSortSettings::MEMBER, \
        &core::PixelSortPatch::MEMBER, LOW, HIGH, STEP, SCALE, std::is_integral_v<TYPE> ? 0 : 2); \
    if (SCALE == 100) control->setSuffix(QStringLiteral(" %")); \
    control->setToolTip(QString::fromUtf8(TIP)); \
    auto* destination = intervals; \
    if (name == "strength" || name == "angle") destination = sorting; \
    if (name.starts_with("threshold_") || name.starts_with("detail_") || name == "hue_offset") destination = analysis; \
    if (name.starts_with("center_") || name == "angular_span" || name == "inner_radius") destination = polar; \
    if (name == "sample_size" || name == "band_width" || name == "seed") destination = sampling; \
    auto* row = keyed(control, property); destination->addWidget(row); \
    pixel_sort_rows_.emplace_back(#MEMBER, row); }
#include "vecto/core/pixel_sort_numbers.inc"
#undef PIXEL_SORT_NUMBER
  root->addWidget(pixel_sort_);
}

void AdvancedEffectControls::refresh_pixel_sort() {
  const bool visible = effect_ && effect_->type == core::EffectType::pixel_sort;
  pixel_sort_->setVisible(visible); if (!visible) return;
  for (const auto& number : pixel_sort_numbers_) show_mixed(*number.control, number.read);
  for (const auto& refresh : pixel_sort_combo_refresh_) refresh();
  show_mixed(*pixel_sort_invert_, [](const auto& e) { return e.pixel_sort.invert_threshold; });
  const auto entries = selected_intents();
  const auto any_selected = [&](const auto& predicate) {
    return entries.empty() ? predicate(*effect_) :
        std::ranges::any_of(entries, [&](const auto* e) { return predicate(*e); });
  };
  const auto uses_metric = [&](core::PixelSortMetric metric) {
    return any_selected([&](const auto& e) {
      return e.pixel_sort.metric == metric || e.pixel_sort.threshold_metric == metric;
    });
  };
  const bool detail = uses_metric(core::PixelSortMetric::detail);
  const bool hue = uses_metric(core::PixelSortMetric::hue);
  const bool seeded = any_selected([](const auto& e) {
    const auto& settings = e.pixel_sort;
    if (settings.length_variation > 0 || settings.stagger > 0 || settings.restart > 0 ||
        settings.output == core::PixelSortOutput::intervals) return true;
    for (const auto property : {"pixel_sort.length_variation", "pixel_sort.stagger", "pixel_sort.restart"})
      if (!core::field_layers_for_target(e.fields, property).empty()) return true;
    return false;
  });
  for (const auto& [name, row] : pixel_sort_rows_)
    row->setVisible(name.starts_with("detail_") ? detail : name == "hue_offset" ? hue : name == "seed" ? seeded : true);
  pixel_sort_polar_->setVisible(any_selected([](const auto& e) {
    return e.pixel_sort.pattern != core::PixelSortPattern::linear;
  }));
  refresh_animation_keys();
}
} // namespace vecto::ui::windows
