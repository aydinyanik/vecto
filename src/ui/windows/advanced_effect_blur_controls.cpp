#include "advanced_effect_controls.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

namespace {
// The selected FX of the Blur category, optionally without Lens Blur.
std::vector<core::EffectSelection> selected_blurs(const core::EditorServices& editor,
    std::vector<core::EffectSelection> targets, bool include_lens_blur) {
  std::erase_if(targets, [&](const auto& selection) {
    const auto* entries = editor.session.displayed_document().effects.effect_entries(selection.definition, selection.effect);
    if (!entries) return true;
    const auto found = std::ranges::find(*entries, selection.effect, &core::EffectEntry::id);
    return found == entries->end() ||
        (!include_lens_blur && found->type == core::EffectType::lens_blur) ||
        core::effect_category(found->type) != core::EffectCategory::blur;
  });
  return targets;
}
}  // namespace

std::vector<core::EffectSelection> AdvancedEffectControls::blur_color_targets() const {
  return selected_blurs(editor_, selected_(core::EffectType::unknown), false);
}

std::vector<core::EffectSelection> AdvancedEffectControls::blur_protect_alpha_targets() const {
  return selected_blurs(editor_, selected_(core::EffectType::unknown), true);
}

void AdvancedEffectControls::setup_blur_color(QVBoxLayout* root) {
  blur_color_ = new QComboBox(this);
  blur_color_->setObjectName(QStringLiteral("EffectBlurColorSpace"));
  blur_color_->setAccessibleName(QStringLiteral("Blur color interpolation"));
  for (const auto label : core::kBlendColorSpaceLabels)
    blur_color_->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  blur_color_->setToolTip(QStringLiteral(
      "Color space used to average blur samples. OKLCH and CIELCH retain averaged chroma "
      "with a circular hue mean; exactly opposing hues become neutral. Linear sRGB is the default. "
      "Sharp and Slope Min/Max retain source colors without averaging, so color interpolation does not apply."));
  blur_color_row_ = keyed(blur_color_, "blur_color_space", QStringLiteral("Color interpolation"));
  root->addWidget(blur_color_row_);
  bind_default(blur_color_, &core::EffectProperties::blur_color_space, core::EffectEntry{}.blur_color_space);
  connect(blur_color_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    apply_once({.blur_color_space = static_cast<core::BlendColorSpace>(index)}, "Set Blur Color Interpolation");
  });

  blur_protect_alpha_ = new MixedStateCheckBox(QStringLiteral("Protect Alpha"), this);
  blur_protect_alpha_->setObjectName(QStringLiteral("EffectBlurProtectAlpha"));
  blur_protect_alpha_->setAccessibleName(QStringLiteral("Blur Protect Alpha"));
  blur_protect_alpha_->setToolTip(QStringLiteral(
      "Keep the source's transparency: the blur only mixes colors inside the existing shape, "
      "so edges stay crisp and nothing spreads into transparent areas."));
  blur_protect_alpha_row_ = keyed(blur_protect_alpha_, "blur_protect_alpha");
  root->addWidget(blur_protect_alpha_row_);
  bind_default(blur_protect_alpha_, &core::EffectProperties::blur_protect_alpha,
      core::EffectEntry{}.blur_protect_alpha);
  connect(blur_protect_alpha_, &QCheckBox::clicked, this, [this](bool value) {
    if (!refreshing_) apply_once({.blur_protect_alpha = value}, "Set Blur Protect Alpha");
  });
}

void AdvancedEffectControls::refresh_blur_color() {
  blur_color_row_->setVisible(effect_ && effect_->type != core::EffectType::lens_blur &&
      core::effect_category(effect_->type) == core::EffectCategory::blur);
  blur_protect_alpha_row_->setVisible(effect_ && core::effect_category(effect_->type) == core::EffectCategory::blur);
  if (!effect_) return;
  std::optional<bool> first_protected;
  bool mixed_protected = false;
  for (const auto& selection : blur_protect_alpha_targets()) {
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(selection.definition, selection.effect);
    const bool value = std::ranges::find(*entries, selection.effect, &core::EffectEntry::id)->blur_protect_alpha;
    if (!first_protected) first_protected = value;
    mixed_protected |= value != *first_protected;
  }
  {
    const QSignalBlocker blocker(blur_protect_alpha_);
    const bool checked = first_protected.value_or(effect_->blur_protect_alpha);
    blur_protect_alpha_->setCheckState(mixed_protected ? Qt::PartiallyChecked
                                                       : checked ? Qt::Checked : Qt::Unchecked);
  }
  std::optional<core::BlendColorSpace> first;
  bool mixed = false;
  bool all_sharp = true;
  for (const auto& selection : blur_color_targets()) {
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(selection.definition, selection.effect);
    const auto& entry = *std::ranges::find(*entries, selection.effect, &core::EffectEntry::id);
    const auto value = entry.blur_color_space;
    all_sharp &= (entry.type == core::EffectType::radial_blur && entry.radial_blur_sharp) ||
        (entry.type == core::EffectType::slope_blur && entry.slope_blur.mode != core::SlopeBlurMode::blur);
    if (!first) first = value;
    mixed |= value != *first;
  }
  blur_color_row_->setEnabled(!all_sharp);
  set_combo_mixed(*blur_color_, mixed, int(first.value_or(effect_->blur_color_space)),
                  QStringLiteral("Multiple blur color modes"));
}

void AdvancedEffectControls::setup_radial_blur(QVBoxLayout* root) {
  radial_ = new QWidget(this);
  auto* radial_layout = new QGridLayout(radial_);
  radial_layout->setContentsMargins(0, 0, 0, 0);
  radial_mode_ = new QComboBox(radial_);
  radial_mode_->setObjectName(QStringLiteral("EffectRadialBlurMode"));
  radial_mode_->setAccessibleName(QStringLiteral("Radial blur mode"));
  radial_mode_->addItems({QStringLiteral("Spin"), QStringLiteral("Zoom")});
  radial_mode_->setToolTip(QStringLiteral("Spin rotates samples around the center. Zoom produces outward rays."));
  radial_sharp_ = new MixedStateCheckBox(QStringLiteral("Sharp"), radial_);
  radial_sharp_->setObjectName(QStringLiteral("EffectRadialBlurSharp"));
  radial_sharp_->setAccessibleName(QStringLiteral("Radial blur Sharp"));
  radial_sharp_->setToolTip(QStringLiteral("Keep the original silhouette crisp over bright, tapered blur trails. "
      "Works with both Spin and Zoom."));
  radial_distance_ = field("Distance", "EffectRadialBlurDistanceField", 0.0, 10000.0, 24.0, 1.0);
  radial_distance_->setToolTip(QStringLiteral("Maximum tangential travel for Spin or radial travel for Zoom"));
  radial_center_x_ = field("Center X", "EffectRadialBlurCenterXField", -1.0e6, 1.0e6, 0.0, 1.0);
  radial_center_y_ = field("Center Y", "EffectRadialBlurCenterYField", -1.0e6, 1.0e6, 0.0, 1.0);
  for (auto* center : {radial_center_x_, radial_center_y_})
    center->setToolTip(QStringLiteral("Blur origin offset from the source's center in local document units. "
        "Zero centers the blur on the source. Supports animation and spatial Fields."));
  radial_layout->addWidget(keyed(radial_mode_, "radial_blur_mode", QStringLiteral("Mode")), 0, 0);
  radial_layout->addWidget(keyed(radial_sharp_, "radial_blur_sharp"), 0, 1);
  radial_layout->addWidget(keyed(radial_distance_, "radial_blur_distance"), 1, 0, 1, 2);
  radial_layout->addWidget(new AttributeGroupTitle(QStringLiteral("Center"), radial_), 2, 0, 1, 2);
  radial_layout->addWidget(keyed(radial_center_x_, "radial_blur_center_x"), 3, 0);
  radial_layout->addWidget(keyed(radial_center_y_, "radial_blur_center_y"), 3, 1);
  root->addWidget(radial_);
  bind_default(radial_mode_, &core::EffectProperties::radial_blur_mode, core::EffectEntry{}.radial_blur_mode);
  bind_default(radial_sharp_, &core::EffectProperties::radial_blur_sharp, core::EffectEntry{}.radial_blur_sharp);
  connect(radial_sharp_, &QCheckBox::clicked, this, [this](bool value) {
    if (!refreshing_) apply_once({.radial_blur_sharp = value}, "Set Radial Blur Sharp");
  });
  connect(radial_mode_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    apply_once({.radial_blur_mode = static_cast<core::RadialBlurMode>(index)}, "Set Radial Blur Mode");
  });
}

void AdvancedEffectControls::refresh_radial_blur_mixed() {
  const auto entries = selected_intents();
  const bool mixed = !entries.empty() && std::ranges::any_of(entries, [&](const auto* value) {
    return value->radial_blur_mode != entries.front()->radial_blur_mode;
  });
  set_combo_mixed(*radial_mode_, mixed, static_cast<int>(effect_->radial_blur_mode),
                  QStringLiteral("Multiple radial blur modes"));
  show_mixed(*radial_sharp_, [](const auto& value) { return value.radial_blur_sharp; });
  show_mixed(*radial_distance_, [](const auto& value) { return value.radial_blur_distance; });
  show_mixed(*radial_center_x_, [](const auto& value) { return value.radial_blur_center_x; });
  show_mixed(*radial_center_y_, [](const auto& value) { return value.radial_blur_center_y; });
}

void AdvancedEffectControls::setup_channel_shuffle(QVBoxLayout* root) {
  channel_shuffle_ = new QWidget(this);
  channel_shuffle_->setObjectName(QStringLiteral("ChannelShuffleEffectControls"));
  auto* layout = new QGridLayout(channel_shuffle_);
  layout->setContentsMargins(0, 0, 0, 0); layout->setHorizontalSpacing(8); layout->setVerticalSpacing(5);
  layout->setColumnStretch(1, 1);
  auto* operation = channel_shuffle_enum("operation", "Operation", &core::ChannelShuffleSettings::operation,
      &core::ChannelShufflePatch::operation, core::channel_shuffle_operation_labels);
  layout->addWidget(new QLabel(QStringLiteral("Operation"), channel_shuffle_), 0, 0);
  layout->addWidget(operation, 0, 1, 1, 2);
  operation->setToolTip(QStringLiteral("Apply to the original destination and selected source. Unchanged bypasses the operation. "
      "AND / OR / XOR use 8-bit values; division by zero gives zero."));
  layout->addWidget(new QLabel(QStringLiteral("Output"), channel_shuffle_), 1, 0);
  layout->addWidget(new QLabel(QStringLiteral("Source"), channel_shuffle_), 1, 1);
  layout->addWidget(new QLabel(QStringLiteral("Amount"), channel_shuffle_), 1, 2);
  const auto row = [&](int index, const char* label, const char* source_name, const char* amount_name,
      core::ChannelShuffleSource core::ChannelShuffleSettings::* source,
      std::optional<core::ChannelShuffleSource> core::ChannelShufflePatch::* source_patch,
      double core::ChannelShuffleSettings::* amount, std::optional<double> core::ChannelShufflePatch::* amount_patch) {
    auto* route = channel_shuffle_enum(source_name, label, source, source_patch, core::channel_shuffle_source_labels);
    route->setToolTip(QStringLiteral("Read channels or derived components from the current FX input. "
        "Hue / HSL / HSV use encoded sRGB and return 0–1 scalars; Hue wraps one turn. "
        "Luminance uses linear Rec.709 weights. Unchanged keeps this output channel."));
    const std::string property = std::string("channel_shuffle.") + amount_name;
    auto* number = settings_number(channel_shuffle_numbers_, &core::EffectEntry::channel_shuffle,
        &core::EffectProperties::channel_shuffle, property, "", amount, amount_patch, 0, 1, 1, 100, 1);
    number->setAccessibleName(QString::fromLatin1(label) + QStringLiteral(" Amount"));
    number->setSuffix(QStringLiteral("%")); number->setMaximumWidth(110);
    number->setToolTip(QStringLiteral("0% keeps the input; 100% applies the operation. Spatial Fields can modulate this amount."));
    auto* caption = new QLabel(QString::fromLatin1(label), channel_shuffle_);
    layout->addWidget(caption, index, 0); layout->addWidget(route, index, 1);
    layout->addWidget(keyed(number, property), index, 2);
  };
#define ROW(INDEX, MEMBER, LABEL) row(INDEX, LABEL, #MEMBER "_source", #MEMBER "_amount", \
    &core::ChannelShuffleSettings::MEMBER##_source, &core::ChannelShufflePatch::MEMBER##_source, \
    &core::ChannelShuffleSettings::MEMBER##_amount, &core::ChannelShufflePatch::MEMBER##_amount)
  ROW(2, red, "Red"); ROW(3, green, "Green"); ROW(4, blue, "Blue"); ROW(5, alpha, "Alpha");
#undef ROW
  root->addWidget(channel_shuffle_);
}

void AdvancedEffectControls::refresh_channel_shuffle() {
  const bool visible = effect_ && effect_->type == core::EffectType::channel_shuffle;
  channel_shuffle_->setVisible(visible); if (!visible) return;
  for (const auto& refresh : channel_shuffle_enum_refresh_) refresh();
  for (const auto& number : channel_shuffle_numbers_)
    show_mixed(*number.control, number.read);
  refresh_animation_keys();
}

void AdvancedEffectControls::setup_chromatic_controls(QVBoxLayout* root) {
  chromatic_aberration_ = new QWidget(this);
  auto* layout = new QGridLayout(chromatic_aberration_);
  layout->setContentsMargins(0, 0, 0, 0);
  chromatic_channels_ = new QComboBox(chromatic_aberration_);
  chromatic_channels_->setObjectName(QStringLiteral("EffectChromaticAberrationChannels"));
  chromatic_channels_->setAccessibleName(QStringLiteral("Split colors"));
  chromatic_channels_->addItems({QStringLiteral("Red + Green"), QStringLiteral("Red + Blue"),
                                QStringLiteral("Green + Blue")});
  initialize_property(chromatic_channels_, 0);
  bind_default(chromatic_channels_, &core::EffectProperties::chromatic_aberration_channels,
               core::ChromaticAberrationChannels::red_green);
  layout->addWidget(keyed(chromatic_channels_, "chromatic_aberration_channels",
                          QStringLiteral("Split colors")), 0, 0, 1, 2);
  chromatic_base_label_ = new QLabel(chromatic_aberration_);
  chromatic_base_label_->setObjectName(QStringLiteral("EffectChromaticAberrationBase"));
  layout->addWidget(chromatic_base_label_, 1, 0, 1, 2);
  chromatic_distance_ = field("Channel Offset", "EffectChromaticAberrationDistanceField",
                              0.0, 10000.0, 8.0, 1.0);
  chromatic_angle_ = field("Angle", "EffectChromaticAberrationAngleField",
                           -180.0, 180.0, 0.0, 1.0);
  layout->addWidget(keyed(chromatic_distance_, "chromatic_aberration_distance"), 2, 0);
  layout->addWidget(keyed(chromatic_angle_, "chromatic_aberration_angle"), 2, 1);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Blending"), chromatic_aberration_), 3, 0, 1, 2);
  for (int i = 0; i < 2; ++i) {
    chromatic_blend_labels_[i] = new QLabel(chromatic_aberration_);
    auto* button = chromatic_blends_[i] = new BlendModeButton(chromatic_aberration_);
    chromatic_blend_labels_[i]->setBuddy(button);
    button->setObjectName(i == 0 ? QStringLiteral("EffectChromaticAberrationFirstBlend")
                                : QStringLiteral("EffectChromaticAberrationSecondBlend"));
    button->setAllowPassThrough(false);
    button->setDefaultValue(core::BlendMode::add);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    const auto member = i == 0 ? &core::EffectProperties::chromatic_aberration_first_blend
                               : &core::EffectProperties::chromatic_aberration_second_blend;
    button->setCallbacks([this, member](core::BlendMode mode) {
      if (refreshing_) return;
      core::EffectProperties p; p.*member = mode; stream(p);
    }, [this] { cancel_gesture(); }, [this, member](core::BlendMode mode) {
      if (refreshing_) return;
      core::EffectProperties p; p.*member = mode;
      if (effect_edit_) commit_gesture();
      else { apply_once(p, "Set Chromatic Aberration Blend Mode"); refresh_after_edit(); }
    });
    layout->addWidget(chromatic_blend_labels_[i], 4, i);
    layout->addWidget(keyed(button, i == 0 ? "chromatic_aberration_first_blend"
                                          : "chromatic_aberration_second_blend"), 5, i);
  }
  connect(chromatic_channels_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
    if (refreshing_ || index < 0) return;
    core::EffectProperties p;
    p.chromatic_aberration_channels = static_cast<core::ChromaticAberrationChannels>(index);
    apply_once(p, "Set Chromatic Aberration Split Colors");
    refresh_after_edit();
  });
  chromatic_background_aware_ = new MixedStateCheckBox(QStringLiteral("Background Aware"), chromatic_aberration_);
  chromatic_background_aware_->setObjectName(QStringLiteral("EffectChromaticAberrationBackgroundAware"));
  chromatic_background_aware_->setAccessibleName(QStringLiteral("Background Aware"));
  chromatic_background_aware_->setToolTip(QStringLiteral("Use the artwork behind the object to fill missing channel coverage."));
  initialize_property(chromatic_background_aware_, false);
  bind_default(chromatic_background_aware_, &core::EffectProperties::chromatic_aberration_background_aware, false);
  layout->addWidget(keyed(chromatic_background_aware_, "chromatic_aberration_background_aware"), 6, 0, 1, 2);
  connect(chromatic_background_aware_, &QCheckBox::clicked, this, [this](bool value) {
    if (refreshing_) return;
    core::EffectProperties p; p.chromatic_aberration_background_aware = value;
    apply_once(p, "Set Chromatic Aberration Background Aware"); refresh_after_edit();
  });
  root->addWidget(chromatic_aberration_);
}

void AdvancedEffectControls::refresh_chromatic_controls() {
  if (!effect_ || effect_->type != core::EffectType::chromatic_aberration) return;
  const auto entries = selected_intents();
  const QSignalBlocker background_block(chromatic_background_aware_);
  chromatic_background_aware_->setChecked(effect_->chromatic_aberration_background_aware);
  show_mixed(*chromatic_background_aware_, [](const auto& e) { return e.chromatic_aberration_background_aware; });
  const bool mixed = std::ranges::any_of(entries, [&](const auto* e) {
    return e->chromatic_aberration_channels != effect_->chromatic_aberration_channels;
  });
  set_combo_mixed(*chromatic_channels_, mixed, static_cast<int>(effect_->chromatic_aberration_channels),
                  {}, QStringLiteral("— Mixed —"));
  const int first = effect_->chromatic_aberration_channels == core::ChromaticAberrationChannels::green_blue ? 1 : 0;
  const int second = effect_->chromatic_aberration_channels == core::ChromaticAberrationChannels::red_green ? 1 : 2;
  const QStringList colors{QStringLiteral("Red"), QStringLiteral("Green"), QStringLiteral("Blue")};
  chromatic_base_label_->setText(mixed ? QStringLiteral("Base: — Mixed — (Normal, bottom)")
      : QStringLiteral("Base: %1 (Normal, bottom)").arg(colors[3 - first - second]));
  for (int i = 0; i < 2; ++i) {
    const auto member = i == 0 ? &core::EffectEntry::chromatic_aberration_first_blend
                               : &core::EffectEntry::chromatic_aberration_second_blend;
    const bool blend_mixed = std::ranges::any_of(entries, [&](const auto* e) {
      return e->*member != (*effect_).*member;
    });
    chromatic_blends_[i]->setMode((*effect_).*member, blend_mixed);
    const auto name = mixed ? QStringLiteral("Split %1").arg(i + 1) : colors[i == 0 ? first : second];
    const auto label = QStringLiteral("%1 blend (%2)").arg(name, i == 0 ? QStringLiteral("middle") : QStringLiteral("top"));
    chromatic_blend_labels_[i]->setText(label);
    chromatic_blends_[i]->setAccessibleName(label);
  }
}

bool AdvancedEffectControls::begin_curve_compare() {
  if (!effect_ || effect_->type != core::EffectType::curves || editor_.session.transaction_active()) return false;
  const auto result = editor_.effects.begin_effect_compare(selected_(core::EffectType::curves));
  if (!result.ok) { failed_(QString::fromStdString(result.message)); return false; }
  curve_compare_token_ = editor_.effects.effect_compare_token();
  previewed_();
  return curve_compare_token_ != 0;
}

void AdvancedEffectControls::end_curve_compare() {
  const auto token = std::exchange(curve_compare_token_, 0);
  if (!token) return;
  editor_.effects.end_effect_compare(token);
  if (!curve_compare_destroying_) previewed_();
}

QColor AdvancedEffectControls::curve_channel_color(std::size_t channel) {
  static const std::array<QColor, 5> colors{
      QColor("#D8D8D8"), QColor("#FF6868"), QColor("#68DB86"), QColor("#709FFF"), QColor("#C9A7EB")};
  return colors[channel];
}

void AdvancedEffectControls::setup_curve_channels() {
  curves_channel_ = new QTabBar(curves_);
  curves_channel_->setObjectName(QStringLiteral("EffectCurvesChannel"));
  curves_channel_->setAccessibleName(QStringLiteral("Editable Curves channel"));
  curves_channel_->setExpanding(true);
  curves_channel_->setDrawBase(false);
  curves_channel_->setElideMode(Qt::ElideNone);
  curves_channel_->setFocusPolicy(Qt::StrongFocus);
  const std::array<QString, 5> labels{"Master", "R", "G", "B", "Alpha"};
  const std::array<QString, 5> names{"Master RGB", "Red", "Green", "Blue", "Alpha"};
  for (int channel = 0; channel < static_cast<int>(labels.size()); ++channel) {
    curves_channel_->addTab(labels[channel]);
    curves_channel_->setTabTextColor(channel, curve_channel_color(channel));
    curves_channel_->setTabToolTip(channel, names[channel] +
        QStringLiteral(" — edit this channel; other curves remain visible and read-only"));
    curves_channel_->setTabWhatsThis(channel, names[channel]);
  }
  auto* toolbar = new QHBoxLayout;
  toolbar->addWidget(curves_channel_, 1);
  auto* view = new MenuButton(curves_);
  view->setObjectName(QStringLiteral("EffectCurvesView"));
  view->setText(QStringLiteral("View"));
  view->setAccessibleName(QStringLiteral("Curve channel visibility"));
  view->setToolTip(QStringLiteral("Show or hide reference curves. The editable channel stays visible."));
  view->setFocusPolicy(Qt::StrongFocus);
  view->setPopupMode(QToolButton::InstantPopup);
  auto* menu = new QMenu(view);
  menu->setObjectName(QStringLiteral("EffectCurvesViewMenu"));
  menu->setPalette(product_palette());
  menu->setStyleSheet(product_theme());
  for (std::size_t channel = 0; channel < names.size(); ++channel) {
    auto* action = menu->addAction(names[channel]);
    curve_visibility_actions_[channel] = action;
    action->setCheckable(true);
    action->setChecked(curve_channel_visible_[channel]);
    action->setEnabled(channel != static_cast<std::size_t>(curves_channel_->currentIndex()));
    connect(action, &QAction::triggered, this, [this, channel](bool visible) {
      const auto active = static_cast<std::size_t>(curves_channel_->currentIndex());
      curve_channel_visible_[channel] = visible || channel == active;
      if (curve_editor_ && effect_ && effect_->type == core::EffectType::curves)
        refresh_curve_presentation(active);
    });
  }
  view->setMenu(menu);
  toolbar->addWidget(view);
  curve_compare_button_ = new HoldCompareButton([this] { return begin_curve_compare(); },
                                               [this] { end_curve_compare(); }, curves_);
  toolbar->addWidget(curve_compare_button_);
  curve_view_button_ = new QToolButton(curves_);
  curve_view_button_->setObjectName(QStringLiteral("ExpandCurvesEditor"));
  curve_view_button_->setText(QStringLiteral("Expand"));
  curve_view_button_->setAccessibleName(QStringLiteral("Expand Curves editor"));
  curve_view_button_->setToolTip(QStringLiteral("Open this same editor in a resizable window."));
  curve_view_button_->setFocusPolicy(Qt::StrongFocus);
  toolbar->addWidget(curve_view_button_);
  curves_layout_->addLayout(toolbar);
  connect(curve_view_button_, &QToolButton::clicked, this, [this] { toggle_curve_view(); });
  setup_curve_point_fields();
  setup_curve_histogram();
  curve_reset_row_ = new QWidget(curves_);
  auto* resets = new QHBoxLayout(curve_reset_row_);
  resets->setContentsMargins(0, 0, 0, 0);
  for (bool all : {false, true}) {
    auto* button = new QToolButton(curves_);
    button->setText(all ? QStringLiteral("Reset All Curves") : QStringLiteral("Reset Channel"));
    button->setObjectName(all ? QStringLiteral("ResetAllCurves") : QStringLiteral("ResetCurveChannel"));
    button->setAccessibleName(button->text());
    button->setFocusPolicy(Qt::StrongFocus);
    button->setToolTip(all
        ? QStringLiteral("Restore Master, Red, Green, Blue and Alpha in one undo step; preserve Mix and enabled state. Animated points cannot be removed.")
        : QStringLiteral("Restore the editable channel to its identity profile. Animated points cannot be removed."));
    resets->addWidget(button);
    connect(button, &QToolButton::clicked, this, [this, all] {
      if (refreshing_ || !effect_ || effect_->type != core::EffectType::curves || !curve_editor_) return;
      if (editor_.session.transaction_active()) {
        failed_(QStringLiteral("Finish or cancel the current gesture before resetting Curves."));
        return;
      }
      core::EffectProperties properties;
      properties.reset_all_curves = all;
      if (!all) properties.curve_channel = core::EffectCurveProperties{
          .channel = static_cast<core::EffectColorChannel>(curves_channel_->currentIndex()),
          .reset_to_identity = true};
      const auto result = editor_.effects.set_effect_properties(selected_(core::EffectType::curves),
          properties, all ? "Reset All Curves" : "Reset Channel");
      if (!result.ok) {
        failed_(QStringLiteral("Curves reset rejected: check target locks, retain animated points, and key coupled handles. ") +
                QString::fromStdString(result.message));
        return;
      }
      refresh_after_edit();
    });
  }
  resets->addStretch();
  curves_layout_->addWidget(curve_reset_row_);
  connect(curves_channel_, &QTabBar::currentChanged, this, [this](int channel) {
    if (refreshing_ || channel < 0) return;
    if (editor_.session.transaction_active()) {
      const QSignalBlocker blocker(curves_channel_);
      curves_channel_->setCurrentIndex(static_cast<int>(displayed_curve_channel_));
      return;
    }
    apply_mixed_state();
    rebuild_curve_editor();
  });
}

void AdvancedEffectControls::refresh_curve_presentation(std::size_t channel) {
  refresh_curve_histogram(channel);
  curve_channel_visible_[channel] = true;
  for (std::size_t other = 0; other < curve_visibility_actions_.size(); ++other) {
    const QSignalBlocker blocker(curve_visibility_actions_[other]);
    curve_visibility_actions_[other]->setChecked(curve_channel_visible_[other]);
    curve_visibility_actions_[other]->setEnabled(other != channel);
  }
  std::vector<SplineProfileEditor::ReferenceCurve> references;
  const auto targets = selected_(core::EffectType::curves);
  for (std::size_t other = 0; other < effect_->curves.channels.size(); ++other) {
    bool mixed = false;
    for (const auto& target : targets) {
      const auto* entries = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
      if (!entries) continue;
      const auto found = std::ranges::find(*entries, target.effect, &core::EffectEntry::id);
      if (found != entries->end() && !same_curve_shape(
              found->curves.channels[other], effect_->curves.channels[other])) mixed = true;
    }
    const auto name = std::array<QString, 5>{"Master RGB", "Red", "Green", "Blue", "Alpha"}[other];
    curves_channel_->setTabToolTip(static_cast<int>(other), name + (mixed
        ? QStringLiteral(" — mixed shapes; graph shows the inspected effect as a reference")
        : QStringLiteral(" — edit this channel; other curves are read-only")));
    if (other == channel || !curve_channel_visible_[other]) continue;
    auto color = curve_channel_color(other);
    color.setAlpha(220);
    references.push_back({effect_->curves.channels[other],
        QPen(color, 1.5, other == 0 ? Qt::DashLine : Qt::SolidLine)});
  }
  curve_editor_->setCurvePresentation(
      QPen(curve_channel_color(channel), 2.5, channel == 0 ? Qt::DashLine : Qt::SolidLine),
      std::move(references), true, true);
  curve_editor_->setAccessibleName(curves_channel_->tabWhatsThis(static_cast<int>(channel)) +
                                  QStringLiteral(" curve editor"));
}

bool AdvancedEffectControls::same_curve_shape(const std::vector<core::SplineProfilePoint>& a,
                             const std::vector<core::SplineProfilePoint>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (a[i].position != b[i].position || a[i].value != b[i].value ||
        a[i].in_handle != b[i].in_handle || a[i].out_handle != b[i].out_handle) return false;
  return true;
}

void AdvancedEffectControls::sync_local(const std::vector<core::EffectSelection>& targets) {
  if (!effect_) return;
  for (const auto& target : targets) {
    if (target.effect != effect_->id) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!entries) return;
    const auto found = std::ranges::find(*entries, target.effect, &core::EffectEntry::id);
    if (found != entries->end()) effect_ = *found;
    return;
  }
}

void AdvancedEffectControls::refresh_after_edit() {
  // Picker/profile/numeric callbacks may still access their source widget.
  QTimer::singleShot(0, this, [this] {
    const QPointer<AdvancedEffectControls> alive(this);
    changed_();
    if (!alive || !effect_) return;
    sync_local(selected_(effect_->type));
    const auto value = effect_;
    setEffect(value ? &*value : nullptr);
  });
}

void AdvancedEffectControls::clear_curve_editor() {
  if (curve_point_row_) {
    curves_layout_->removeWidget(curve_point_row_);
    curve_point_row_->hide();
  }
  if(curve_key_row_) {
    curves_layout_->removeWidget(curve_key_row_); curve_key_row_->hide();
    curve_key_row_->deleteLater(); curve_key_row_=nullptr;
  }
  if (!curve_editor_) return;
  curve_selections_[displayed_curve_channel_]=curve_editor_->selected_point_ids();
  curves_layout_->removeWidget(curve_editor_);
  curve_editor_->hide();
  curve_editor_->deleteLater(); curve_editor_ = nullptr;
}

void AdvancedEffectControls::rebuild_curve_editor(bool same_effect) {
  if (!effect_ || effect_->type != core::EffectType::curves) { clear_curve_editor(); return; }
  const auto channel = static_cast<std::size_t>(curves_channel_->currentIndex());
  const auto targets = selected_(effect_->type);
  std::vector<std::string> structure{effect_->id.text(), std::to_string(channel)};
  for (const auto& target : targets) {
    structure.push_back(target.definition.text()); structure.push_back(target.effect.text());
  }
  if (curve_refresh_.update(editor_, {}, std::move(structure), true) && curve_editor_) {
    curve_editor_->setProfile(effect_->curves.channels[channel]);
    refresh_curve_editor_state(channel, targets);
    refresh_curve_point_fields(); refresh_animation_keys();
    return;
  }
  // Inspect focus at reconstruction time, not when a deferred edit refresh was queued.
  const bool restore_focus = same_effect && curve_editor_ && curve_editor_->hasFocus() &&
      displayed_curve_channel_ == static_cast<std::size_t>(curves_channel_->currentIndex());
  clear_curve_editor();
  displayed_curve_channel_ = channel;
  const auto source = effect_->id;
  curve_editor_ = new SplineProfileEditor(editor_, SplineProfileEditor::Owner::effect,
      source, "effect.curves", effect_->curves.channels[channel], 0.0, 1.0, curve_selections_[channel],
      [this](std::vector<core::Uuid>) { refresh_curve_point_fields(); refresh_animation_keys(); },
      [this] { refresh_after_edit(); },
      [this] { refresh_curve_point_fields(); previewed_(); }, failed_, curves_,
      [this, channel, targets, source](const std::vector<core::SplineProfilePoint>& profile, bool) {
        core::EffectProperties properties;
        properties.curve_channel = core::EffectCurveProperties{
            .channel = static_cast<core::EffectColorChannel>(channel),
            .source_effect = source, .points = profile, .coordinate = curve_coordinate_edit_};
        const auto result = editor_.effects.set_effect_properties(targets, properties, "Edit Curves");
        if (result.ok) sync_local(targets);
        return result;
      });
  curve_editor_->setObjectName(QStringLiteral("EffectCurvesEditor"));
  curve_editor_->setMinimumHeight(curve_expanded_open_ ? 260 : 190);
  refresh_curve_editor_state(channel, targets);
  curve_editor_->setDefaultValue(linear_profile_default(0.0, 1.0));
  curve_editor_->setWholeProfileApplyCallback([this, channel, targets](const auto&, bool) {
    core::EffectProperties properties;
    properties.curve_channel = core::EffectCurveProperties{
        .channel = static_cast<core::EffectColorChannel>(channel), .reset_to_identity = true};
    const auto result = editor_.effects.set_effect_properties(targets, properties, "Reset Curves Channel");
    if (result.ok) sync_local(targets);
    return result;
  });
  auto provider=[this,channel] {
    std::vector<core::AnimationPropertyAddress> addresses;
    if(!effect_ || !curve_editor_) return addresses;
    const auto& source=effect_->curves.channels[channel];
    for(const auto& target:selected_(core::EffectType::curves)) {
      const auto address=core::effect_animation_property(target.effect,{});
      auto field=std::string_view(address);
      const auto* effect=core::effect_animation_target(editor_.session.displayed_document(),target.definition,field);
      if(!effect || effect->type!=core::EffectType::curves) continue;
      const auto& points=effect->curves.channels[channel];
      if(points.size()<2) continue;
      for(const auto& id:curve_editor_->selected_point_ids()) {
        const auto found=std::ranges::find(source,id,&core::SplineProfilePoint::id);
        if(found==source.end()) continue;
        const auto mapped=core::corresponding_profile_index(std::size_t(found-source.begin()),source.size(),points.size());
        if(!mapped) return std::vector<core::AnimationPropertyAddress>{};
        const auto index=*mapped;
        const auto& point=points[index];
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if(core::profile_animation_field_used(ID,index,points.size())) addresses.push_back({target.definition,core::effect_animation_property(target.effect,core::effect_curve_point_field(channel,point.id,ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
      }
    }
    return addresses;
  };
  auto* caption=new QLabel(QStringLiteral("Selected Points"),curves_);
  caption->setAccessibleName(QStringLiteral("Selected curve points"));
  caption->setToolTip(QStringLiteral("Key selected point values and tangent axes in the active channel."));
  caption->setBuddy(curve_editor_);
  const auto bound=animation_controls_.row(editor_,caption,
      {.animatable=true,.addresses=std::move(provider),.compound=true},changed_,failed_,curves_);
  bound.key->bindField(curve_editor_); curve_key_row_=bound.widget;
  const int footer = curves_layout_->indexOf(curve_reset_row_);
  curves_layout_->insertWidget(footer, curve_key_row_);
  curves_layout_->insertWidget(footer+1, curve_editor_, 1);
  curves_layout_->insertWidget(footer+2, curve_point_row_);
  curve_point_row_->show();
  refresh_curve_point_fields();
  refresh_animation_keys();
  if (restore_focus && curve_editor_->isEnabled() && curves_->isVisible()) {
    curve_editor_->show();
    curve_editor_->setFocus(Qt::OtherFocusReason);
  }
}

void AdvancedEffectControls::refresh_curve_editor_state(std::size_t channel, const std::vector<core::EffectSelection>& targets) {
  refresh_curve_presentation(channel);
  const auto entries = selected_intents();
  const bool compatible = !entries.empty() && std::ranges::all_of(entries, [&](const auto* entry) {
    return entry->type == core::EffectType::curves &&
        entry->curves.channels[channel].size() == effect_->curves.channels[channel].size();
  });
  curve_editor_->setEnabled(!targets.empty());
  auto shared_count=effect_->curves.channels[channel].size();
  for(const auto* entry:entries) shared_count=std::min(shared_count,entry->curves.channels[channel].size());
  curve_editor_->setCorrespondingPointCount(shared_count,!compatible);
  curve_editor_->setProperty("vectoMixed", curves_channel_->property("vectoMixed"));
  auto description = curve_editor_->accessibleDescription();
  const auto endpoint_hint = QStringLiteral(
      "Different point counts: endpoints and shared interior ordinals edit/key together; unmatched points stay owner-local. "
      "Reset Channel and Reset All Curves remain available, subject to locks and animation rules. ");
  description.remove(endpoint_hint);
  description.remove(QStringLiteral("Multiple curve shapes. "));
  if (curves_channel_->property("vectoMixed").toBool())
    description.prepend(QStringLiteral("Multiple curve shapes. "));
  if (!compatible) description.prepend(endpoint_hint);
  curve_editor_->setAccessibleDescription(description);
  curve_editor_->setToolTip(description);
}

void AdvancedEffectControls::setup_curve_histogram() {
  curve_histogram_ = new HistogramControls(
      [this] { return std::pair{editor_.timeline.current_frame(), editor_.frame.scene().generation}; },
      [this] { previewed_(); },
      [this](HistogramPresentation view) { if (curve_editor_) curve_editor_->setHistogram(std::move(view)); }, curves_);
  curves_layout_->addWidget(curve_histogram_);
}

void AdvancedEffectControls::refresh_curve_histogram(std::size_t channel) {
  refresh_effect_histogram(curve_histogram_, core::EffectType::curves, channel, "Curves");
}

void AdvancedEffectControls::refresh_effect_histogram(HistogramControls* controls, core::EffectType type,
                              std::size_t channel, const char* label_name) {
  if (!controls) return;
  const auto& document = editor_.session.displayed_document();
  std::vector<HistogramOwner> owners;
  const auto selections = selected_(type);
  for (const auto& selection : selections) {
    auto nodes = document.appearance.style_owners(selection.definition);
    if (document.contains_node(selection.definition)) nodes.push_back(selection.definition);
    for (const auto& node : nodes) {
      const application::HistogramSource source{editor_.frame.scene().playback.session_id, node, selection.effect};
      if (std::ranges::any_of(owners, [&](const auto& owner) { return owner.source == source; })) continue;
      auto label = QString::fromStdString(std::string(document.name_of(node)));
      if (selections.size() > 1) if (const auto* entries = document.effects.effect_entries(selection.definition, selection.effect)) {
        const auto effect = std::ranges::find(*entries, selection.effect, &core::EffectEntry::id);
        label += QStringLiteral(" · %1 %2").arg(QString::fromLatin1(label_name)).arg(std::distance(entries->begin(), effect)+1);
      }
      owners.push_back({source, std::move(label)});
    }
  }
  controls->setOwners(std::move(owners));
  controls->setSelectedChannel(static_cast<unsigned>(channel));
}

}  // namespace vecto::ui::windows
