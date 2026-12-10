#include "advanced_effect_controls.hpp"

namespace vecto::ui::windows {
void AdvancedEffectControls::setup_databend(QVBoxLayout* root) {
  databend_ = new QWidget(this); databend_->setObjectName(QStringLiteral("DatabendEffectControls"));
  auto* layout = new QVBoxLayout(databend_);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  const auto combo = [&]<class T>(const char* name, const char* label,
      T core::DatabendSettings::* member, std::optional<T> core::DatabendPatch::* patch,
      const QStringList& labels) {
    const auto property = std::string("databend.") + name;
    auto* control = new QComboBox(databend_);
    control->setObjectName(QString::fromStdString(property));
    control->setAccessibleName(QString::fromUtf8(label)); control->addItems(labels);
    const auto apply = [this, patch](T value) {
      core::EffectProperties edit; edit.databend.emplace().*patch = value;
      const QPointer<AdvancedEffectControls> alive(this);
      apply_once(edit, "Set Databending"); if (alive) refresh_databend();
    };
    bind_property_default(control, core::DatabendSettings{}.*member, apply);
    connect(control, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, apply](int index) {
      if (!refreshing_ && index >= 0) apply(static_cast<T>(index));
    });
    auto* row = keyed(control, property, QString::fromUtf8(label)); layout->addWidget(row);
    databend_combo_refresh_.push_back([this, control, member] {
      const auto entries = selected_intents();
      const auto value = (entries.empty() ? effect_->databend : entries.front()->databend).*member;
      const bool mixed = std::ranges::any_of(entries, [&](const auto* e) { return e->databend.*member != value; });
      set_combo_mixed(*control, mixed, int(value));
    });
    return row;
  };
  combo("mode", "Mode", &core::DatabendSettings::mode, &core::DatabendPatch::mode, {"Buffer Slip", "Bit Damage"});
  // Damage is the shared FX page title; the byte/bit rows and folded randomness follow.
  auto* top = layout;
  const auto group = [&](const char* title) {
    auto* widget = new QWidget(databend_);
    auto* rows = new QVBoxLayout(widget); rows->setContentsMargins(0, 0, 0, 0); rows->setSpacing(5);
    if (title) rows->addWidget(new AttributeGroupTitle(QString::fromUtf8(title), widget));
    top->addWidget(widget); return rows;
  };
  auto* damage = group(nullptr);
  auto* bytes = group("Byte / Bit Operation");
  QVBoxLayout* randomness{};
  auto* fold = new CollapsibleAttributeSection(QStringLiteral("Randomness"), [&](QWidget* parent) {
    auto* body = new QWidget(parent);
    randomness = new QVBoxLayout(body); randomness->setContentsMargins(0, 0, 0, 0); randomness->setSpacing(5);
    return body;
  }, databend_);
  fold->setDefaultExpanded(false); top->addWidget(fold);
  layout = bytes;
  databend_bit_rows_.push_back(combo("bit_operation", "Bit Operation", &core::DatabendSettings::bit_operation,
      &core::DatabendPatch::bit_operation, {"Flip", "Clear"}));
#define DATABEND_NUMBER(TYPE, MEMBER, DEFAULT, LOW, HIGH, STEP, SCALE, SPATIAL, LABEL, TIP) { \
  const auto property = std::string("databend.") + #MEMBER; \
  auto* control = settings_number(databend_numbers_, &core::EffectEntry::databend, &core::EffectProperties::databend, \
      property, LABEL, &core::DatabendSettings::MEMBER, &core::DatabendPatch::MEMBER, LOW, HIGH, STEP, SCALE, std::is_integral_v<TYPE> ? 0 : 2); \
  if (SCALE == 100) control->setSuffix(QStringLiteral("%")); \
  control->setToolTip(QString::fromUtf8(TIP)); auto* row = keyed(control, property); \
  (property == "databend.seed" || property == "databend.evolution" ? randomness : \
   property == "databend.density" || property == "databend.cell_size" || property == "databend.chunk_size" ? damage : bytes)->addWidget(row); \
  if (property == "databend.bit_mask") databend_bit_rows_.push_back(row); \
  if (property == "databend.read_offset" || property == "databend.row_stride" || property == "databend.channel_offset") databend_slip_rows_.push_back(row); }
#include "vecto/core/databend_numbers.inc"
#undef DATABEND_NUMBER
  databend_alpha_ = new MixedStateCheckBox(QStringLiteral("Preserve Alpha"), databend_);
  databend_alpha_->setObjectName(QStringLiteral("databend.preserve_alpha"));
  databend_alpha_->setToolTip(QStringLiteral("Keep the incoming silhouette. Off also transports or damages alpha within the input bounds."));
  const auto alpha = [this](bool value) {
    core::EffectProperties edit; edit.databend.emplace().preserve_alpha = value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit, "Set Databending Alpha"); if (alive) refresh_databend();
  };
  bind_property_default(databend_alpha_, true, alpha);
  connect(databend_alpha_, &QCheckBox::clicked, this, [this, alpha](bool value) { if (!refreshing_) alpha(value); });
  damage->addWidget(keyed(databend_alpha_, "databend.preserve_alpha"));
  layout = top;
  root->addWidget(databend_);
}

void AdvancedEffectControls::refresh_databend() {
  const bool visible = effect_ && effect_->type == core::EffectType::databend;
  databend_->setVisible(visible); if (!visible) return;
  for (const auto& refresh : databend_combo_refresh_) refresh();
  for (const auto& number : databend_numbers_) show_mixed(*number.control, number.read);
  show_mixed(*databend_alpha_, [](const auto& e) { return e.databend.preserve_alpha; });
  const auto entries = selected_intents();
  const auto mode = effect_->databend.mode;
  const bool mixed = std::ranges::any_of(entries, [&](const auto* e) { return e->databend.mode != mode; });
  for (auto* row : databend_slip_rows_) row->setVisible(mixed || mode == core::DatabendMode::buffer_slip);
  for (auto* row : databend_bit_rows_) row->setVisible(mixed || mode == core::DatabendMode::bit_damage);
  refresh_animation_keys();
}
} // namespace vecto::ui::windows
