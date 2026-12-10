#include "video_denoise_effect_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "attribute_help.hpp"
#include "../field_menu_command.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include <QtWidgets/QPushButton>
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {
template <class T, std::size_t N>
void VideoDenoiseEffectControls::add_choice(const char* caption, const char* name, const std::array<std::string_view, N>& labels,
    T core::VideoDenoiseSettings::* member, std::optional<T> core::VideoDenoisePatch::* edit, const char* tip) {
  const std::string id = std::string("video_denoise.") + name;
  auto* combo = new QComboBox(this);
  combo->setAccessibleName(QStringLiteral("Video Denoise ") + caption); combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) combo->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  combo->setToolTip(tip); bind(combo, id);
  updates_.push_back([combo,member,id](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(combo); combo->setProperty("vectoMixed", mixed); combo->setCurrentIndex(mixed ? -1 : int(first));
  });
  const auto submit = [this,edit](T value) { core::VideoDenoisePatch patch; patch.*edit = value; apply_discrete(patch); };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [submit](int value) {
    if (value >= 0) submit(static_cast<T>(value));
  });
  bind_property_default(combo, core::VideoDenoiseSettings{}.*member, submit);
  auto* row = new QWidget(this); auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0,0,0,0); row_layout->setSpacing(5);
  combo->setParent(row);
  auto* label = new QLabel(caption, row); label->setBuddy(combo);
  row_layout->addWidget(label); row_layout->addWidget(combo, 1); layout_->addWidget(row);
}
VideoDenoiseEffectControls::VideoDenoiseEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("VideoDenoiseEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0,0,0,0); layout_->setSpacing(5); layout_->setAlignment(Qt::AlignTop);
  add_choice("Apply To", "apply_to", core::video_denoise_apply_to_labels,
      &core::VideoDenoiseSettings::apply_to, &core::VideoDenoisePatch::apply_to,
      "Image cleans the visible picture. Key Only cleans the analysis input of the next enabled Delta Keyer in this scope.");
  constexpr std::array tips{
      "Noise reduction amount. Zero preserves the input exactly and skips denoise processing.",
      "Colour-noise reduction relative to Strength. Protects strong colour boundaries.",
      "Protects fine edges and texture from smoothing; does not sharpen or restore rejected noise."};
  static_assert(tips.size() == core::kVideoDenoiseParameters.size());
  for (std::size_t i = 0; i < core::kVideoDenoiseParameters.size(); ++i) {
    const auto spec = core::kVideoDenoiseParameters[i];
    const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::VideoDenoiseSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Video Denoise ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = 1, .step = spec.scrub_step,
         .suffix = QStringLiteral(" %")}, this);
    auto* field = wrapper->editor(); field->setToolTip(tips[i]); bind(field, id);
    updates_.push_back([wrapper,field,spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this,spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit Video Denoise",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::VideoDenoisePatch patch; patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties; properties.video_denoise = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout_->addWidget(wrapper);
  }
  add_choice("Quality", "quality", core::video_denoise_quality_labels,
      &core::VideoDenoiseSettings::quality, &core::VideoDenoisePatch::quality,
      "Sets the motion-estimation budget. All tiers validate both adjacent timeline frames and fall back when samples are unreliable.");
  const auto add_toggle = [this](const char* label, const char* id, bool core::VideoDenoiseSettings::*member,
      std::optional<bool> core::VideoDenoisePatch::*patch_member, const char* tip) {
    auto* box = new MixedStateCheckBox(label, this, core::VideoDenoiseSettings{}.*member);
    box->setAccessibleName(QStringLiteral("Video Denoise %1").arg(label));
    box->setToolTip(tip);
    bind(box, std::string("video_denoise.") + id);
    updates_.push_back([box,member](const Entries& entries) {
      const bool first = entries.front().settings.*member;
      const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
      const QSignalBlocker blocker(box);
      box->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
    });
    connect(box, &QCheckBox::checkStateChanged, this, [this,patch_member](Qt::CheckState value) {
      if (refreshing_ || value == Qt::PartiallyChecked) return;
      core::VideoDenoisePatch patch; patch.*patch_member = value == Qt::Checked;
      apply_discrete(patch);
    });
    layout_->addWidget(box);
    return box;
  };
  add_toggle("Show Difference", "show_difference", &core::VideoDenoiseSettings::show_difference,
      &core::VideoDenoisePatch::show_difference,
      "Replaces the output with a black-and-white mask of how much each pixel changed. Black means unchanged. Steps when animated.");
  auto* gain = add_toggle("Auto Gain", "auto_gain", &core::VideoDenoiseSettings::auto_gain,
      &core::VideoDenoisePatch::auto_gain,
      "Brightens the difference mask relative to its average change so subtle denoising is visible. Off shows the true change. Steps when animated.");
  updates_.push_back([gain](const Entries& entries) {
    gain->setEnabled(std::ranges::any_of(entries, [](const auto& t) { return t.settings.show_difference; }));
  });
  auto* status = new QLabel(this); status->setObjectName("VideoDenoiseStatus"); status->setWordWrap(true);
  status->setAccessibleName("Video Denoise status"); bind_attribute_help(status,"VideoDenoiseStatus");
  layout_->addWidget(status);
  auto* pair = new QPushButton("Place Delta Keyer After",this); pair->setObjectName("PairVideoDenoise");
  bind_attribute_help(pair,"PairVideoDenoise"); layout_->addWidget(pair);
  connect(pair,&QPushButton::clicked,this,[this,pair] {
    ui::run_field_menu_command(pair,this,[this] {
      if (gesture_) gesture_.commit();
      const auto result = editor_.effects.pair_video_denoise(selected_(core::EffectType::video_denoise));
      if (!result.ok) failed_(QString::fromStdString(result.message)); else { refresh(); changed_(); }
    });
  });
  updates_.push_back([this,status,pair](const Entries& entries) {
    QStringList messages; bool needs_pair{};
    for (const auto& t : entries) {
      const auto* effects = editor_.session.displayed_document().effects.effect_entries(t.selection.definition);
      if (!effects) continue;
      const auto at = std::ranges::find(*effects,t.selection.effect,&core::EffectEntry::id);
      if (at == effects->end()) continue;
      const auto next = std::find_if(at+1,effects->end(),[&](const auto& e) { return e.enabled && e.group==at->group; });
      const bool paired = next!=effects->end() && next->type==core::EffectType::delta_keyer;
      needs_pair |= !paired;
      if (t.settings.apply_to == core::VideoDenoiseApplyTo::key_only)
        messages << (paired ? QStringLiteral("Paired: Delta Keyer (%1)").arg(QString::fromStdString(next->id.text()).right(8)) :
            QStringLiteral("Key Only: next enabled effect must be Delta Keyer in this scope. Colour unchanged."));
      const auto append_status = [&](const auto& styles) {
        for (const auto& style:styles) for (const auto& fx:style.effects) if (fx.effect==t.selection.effect) {
          if (fx.denoise_upstream_temporal) messages << QStringLiteral("An earlier temporal effect is omitted from neighbouring samples. Move Video Denoise before temporal effects for reliable results.");
          if (fx.denoise_limited) messages << QStringLiteral("Temporal: limited — repeated/held source frames, overlapping interpolated frames, or incomplete input provenance.");
          if (fx.denoise_pending || fx.denoise_boundary) messages << QStringLiteral("Temporal: pending or boundary input.");
          if (fx.video_denoise.strength>0 && fx.temporal_samples.empty()) messages << QStringLiteral("Spatial only: no independent temporal input.");
        }
      };
      const auto& scene = editor_.evaluation.evaluator().scene();
      for (const auto& item:scene.items) append_status(item.style_program);
      for (const auto& scope:scene.paint_scopes) append_status(scope.filters);
    }
    messages.removeDuplicates();status->setText(messages.join('\n'));status->setVisible(!messages.empty());pair->setEnabled(needs_pair);
  });
  hide();
}
VideoDenoiseEffectControls::~VideoDenoiseEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool VideoDenoiseEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }
void VideoDenoiseEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::video_denoise;
  setVisible(active_); if (active_) refresh();
}
auto VideoDenoiseEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::video_denoise)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::video_denoise) result.push_back({t, found->video_denoise});
  }
  return result;
}
std::vector<core::AnimationPropertyAddress> VideoDenoiseEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}
void VideoDenoiseEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bind_attribute_help(field, QString::fromStdString("effect.item." + property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this,property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
}
void VideoDenoiseEffectControls::apply_discrete(const core::VideoDenoisePatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Video Denoise", [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  core::EffectProperties properties; properties.video_denoise = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}
void VideoDenoiseEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void VideoDenoiseEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets(); if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void VideoDenoiseEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true; std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}
} // namespace vecto::ui::windows
