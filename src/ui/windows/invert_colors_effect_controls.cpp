#include "invert_colors_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QChar>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {
InvertColorsEffectControls::InvertColorsEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("InvertColorsEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  auto* channels = new QComboBox(this);
  for (const auto label : core::invert_colors_channels_labels)
    channels->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  channels->setAccessibleName("Invert Colors Channels");
  channels->setPlaceholderText(QString(QChar(0x2014)));
  channels->setToolTip("RGB Together inverts all color channels and preserves alpha. Per Channel controls red, green, blue "
      "and alpha separately. Fields drive the amounts of the current mode.");
  bind(channels, "channels");
  updates_.push_back([channels](const Entries& entries) {
    const auto first = entries.front().settings.channels;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.channels != first; });
    const QSignalBlocker blocker(channels);
    channels->setProperty("vectoMixed", mixed); channels->setCurrentIndex(mixed ? -1 : int(first));
  });
  connect(channels, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) {
    if (refreshing_ || value < 0) return;
    P p; p.channels = static_cast<core::InvertColorsChannels>(value); apply(properties(p));
  });
  bind_property_default(channels, S{}.channels, [this](core::InvertColorsChannels value) {
    P p; p.channels = value; apply(properties(p));
  });
  auto* row = new QWidget(this);
  auto* row_layout = new QHBoxLayout(row); row_layout->setContentsMargins(0, 0, 0, 0); row_layout->setSpacing(5);
  auto* caption = new QLabel("Channels", row); caption->setBuddy(channels);
  row_layout->addWidget(caption); row_layout->addWidget(channels, 1); layout_->addWidget(row);
  const auto together = core::InvertColorsChannels::together, per_channel = core::InvertColorsChannels::per_channel;
  add(number("RGB", "amount", &S::amount, &P::amount), together);
  add(new AttributeGroupTitle("Per Channel", this), per_channel);
  auto* red = number("Red", "red", &S::red, &P::red); add(red, per_channel);
  auto* green = number("Green", "green", &S::green, &P::green); add(green, per_channel);
  pair_property_rows(layout_, red, green);
  auto* blue = number("Blue", "blue", &S::blue, &P::blue); add(blue, per_channel);
  auto* alpha = number("Alpha", "alpha", &S::alpha, &P::alpha); add(alpha, per_channel);
  pair_property_rows(layout_, blue, alpha);
  hide();
}

InvertColorsEffectControls::~InvertColorsEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool InvertColorsEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void InvertColorsEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::invert_colors;
  setVisible(active_); if (active_) refresh();
}
auto InvertColorsEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::invert_colors)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::invert_colors) result.push_back({t, found->invert_colors});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> InvertColorsEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}
void InvertColorsEffectControls::bind(QWidget* field, const char* name) {
  const auto id = std::string("invert_colors.") + name; field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); }, .property = id},
      [this] { refresh(); changed_(); }, failed_, this);
}
core::EffectProperties InvertColorsEffectControls::properties(const P& patch) {
  core::EffectProperties p; p.invert_colors = patch; return p;
}
void InvertColorsEffectControls::add(QWidget* widget, core::InvertColorsChannels mode) {
  layout_->addWidget(widget); mode_rows_.push_back({widget, mode});
}
QWidget* InvertColorsEffectControls::number(const char* label, const char* name, double S::* member,
    std::optional<double> P::* edit) {
  auto* wrapper = ui::make_numeric_field(label, (S{}.*member)*100,
      {.accessible_name = QStringLiteral("Invert Colors ") + label, .minimum = 0, .maximum = 100,
       .decimals = 1, .step = 1, .suffix = QStringLiteral(" %")}, this);
  auto* field = wrapper->editor(); bind(field, name);
  field->setToolTip(QStringLiteral("%1 inversion: 0% preserves the channel; 100% fully inverts it. Can be driven by a Field.").arg(label));
  updates_.push_back([field, member](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; }), first*100);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, edit](double value) {
    if (refreshing_) return;
    P patch; patch.*edit = value/100; stream(properties(patch));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}
bool InvertColorsEffectControls::begin() {
  return gesture_.begin_effects("Edit Invert Colors", [this]() -> const Entries& { return gesture_start_ = targets(); });
}
bool InvertColorsEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), p))) return false;
  previewed_(); return true;
}
void InvertColorsEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (stream(p)) gesture_.commit();
}
void InvertColorsEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void InvertColorsEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  for (const auto& [widget, mode] : mode_rows_)
    widget->setVisible(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.channels == mode; }));
  bindings_.refresh();
}
void InvertColorsEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
