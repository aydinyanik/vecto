#include "combine_channels_controls.hpp"

#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "property_reset.hpp"

#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"

#include <QtCore/QChar>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {

CombineChannelsControls::CombineChannelsControls(core::EditorServices& editor, SelectionProvider selected,
                                                 std::function<void()> changed, std::function<void()> previewed,
                                                 std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent),
      editor_(editor),
      selected_(std::move(selected)),
      changed_(std::move(changed)),
      previewed_(std::move(previewed)),
      failed_(std::move(failed)) {
  setObjectName("CombineChannelsControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);
  layout_->addWidget(new AttributeGroupTitle(QStringLiteral("Channels"), this));
  using Settings = core::CombineChannelsSettings;
  using Patch = core::CombineChannelsPatch;
  channel(QStringLiteral("Red From"), "combine_channels.red_source", &Settings::red_source, &Patch::red_source);
  channel(QStringLiteral("Green From"), "combine_channels.green_source", &Settings::green_source, &Patch::green_source);
  channel(QStringLiteral("Blue From"), "combine_channels.blue_source", &Settings::blue_source, &Patch::blue_source);
  channel(QStringLiteral("Alpha From"), "combine_channels.alpha_source", &Settings::alpha_source, &Patch::alpha_source);
}

CombineChannelsControls::~CombineChannelsControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool CombineChannelsControls::gestureActive() const { return static_cast<bool>(gesture_); }

void CombineChannelsControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::combine_channels;
  setVisible(active_);
  if (active_) refresh();
}

void CombineChannelsControls::channel(const QString& label, const std::string& property,
                                      Source core::CombineChannelsSettings::*member,
                                      std::optional<Source> core::CombineChannelsPatch::*patch) {
  auto* combo = new QComboBox(this);
  for (const auto name : core::kCombineChannelsSourceLabels)
    combo->addItem(QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())));
  combo->setAccessibleName(label);
  combo->setPlaceholderText(QString(QChar(0x2014)));
  bind(combo, property);
  auto* wrapper = new QWidget(this);
  auto* row = new QHBoxLayout(wrapper);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(5);
  auto* caption = new QLabel(label, wrapper);
  caption->setBuddy(combo);
  row->addWidget(caption);
  row->addWidget(combo, 1);
  layout_->addWidget(wrapper);
  updates_.push_back([combo, member](const Entries& entries) {
    const auto value = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& target) { return target.settings.*member != value; });
    const QSignalBlocker blocker(combo);
    combo->setProperty("vectoMixed", mixed);
    combo->setCurrentIndex(mixed ? -1 : static_cast<int>(value));
  });
  const auto set = [this, patch](Source value) {
    core::CombineChannelsPatch edit;
    edit.*patch = value;
    apply({.combine_channels = edit});
  };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, set](int value) {
    if (!refreshing_ && value >= 0) set(static_cast<Source>(value));
  });
  bind_property_default(combo, core::CombineChannelsSettings{}.*member, set);
}

auto CombineChannelsControls::targets() const -> Entries {
  Entries result;
  for (const auto& target : gesture_ ? gesture_.effects() : selected_(core::EffectType::combine_channels)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == target; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, target.effect, &core::EffectEntry::id);
    if (found == entries->end() || found->type != core::EffectType::combine_channels) continue;
    result.push_back({target, found->combine_channels});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> CombineChannelsControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& target : targets())
    result.push_back({target.selection.definition, core::effect_animation_property(target.selection.effect, property)});
  return result;
}

void CombineChannelsControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field,
                    {.animatable = true, .addresses = [this, property] { return addresses(property); }, .property = property},
                    [this] {
                      refresh();
                      changed_();
                    },
                    failed_, this);
  bind_attribute_help(field, QStringLiteral("effect.item.") + QString::fromStdString(property));
}

void CombineChannelsControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Combine Channels", [this]() -> const Entries& { return gesture_start_ = targets(); }))
    return;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}

void CombineChannelsControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void CombineChannelsControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}

void CombineChannelsControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true;
  std::vector<std::string> structure;
  for (const auto& target : targets()) {
    structure.push_back(target.selection.definition.text());
    structure.push_back(target.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
