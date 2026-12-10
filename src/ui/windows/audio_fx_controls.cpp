#include "audio_fx_controls.hpp"
#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "mixed_value_widgets.hpp"
#include "hierarchy_audio_fx.hpp"
#include "slice005_controls.hpp"
#include "../field_menu_command.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QMenu>
#include <QtCore/QRegularExpression>
#include <QtCore/QTimer>

namespace vecto::ui::windows {
AudioFxControls::AudioFxControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void()> preview, std::function<void(QString)> error)
    : editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)), error_(std::move(error)) {
  setObjectName("audioFxAttributes");
  layout_ = new QVBoxLayout(this); layout_->setContentsMargins(0, 0, 0, 0);
}

auto AudioFxControls::addresses(int index, std::string_view member) const -> Addresses {
  Addresses result;
  for (const auto& ref : targets(index))
    if (const auto address = audio_fx_property(editor_.session.document(), ref, member);
        std::ranges::find(result, address) == result.end()) result.push_back(address);
  return result;
}

std::vector<core::AudioFxSelection> AudioFxControls::targets(int index) const {
  std::vector<core::AudioFxSelection> result;
  auto selection = rows_.empty() ? editor_.images.selected_audio_fx() : rows_;
  if (selection.empty()) for (const auto& owner : editor_.images.audio_fx_owners()) selection.push_back({owner, {}});
  for (const auto& ref : selection) {
    const auto* tag = core::audio_fx_tag(editor_.session.document(), ref);
    if (!tag) continue;
    const auto& chain = *core::audio_fx_definition(editor_.session.document(), tag->id)->audio_fx;
    if (effect_page_) {
      if (std::ranges::find(chain.effects, ref.effect, &core::AudioEffect::id) != chain.effects.end()) result.push_back(ref);
    } else if (index < 0) result.push_back({ref.owner, {}, tag->id});
    else if (std::size_t(index) < chain.effects.size())
      result.push_back({ref.owner, chain.effects[std::size_t(index)].id, tag->id});
  }
  return result;
}

void AudioFxControls::command(const core::ActionResult& result) {
  if (!result.ok) error_(QString::fromStdString(result.message));
  changed_(); refresh();
}

void AudioFxControls::submit(int index, std::string_view member, const core::AnimationValue& value, bool finish) {
  if (refreshing_ || (!gesture_ && editor_.session.transaction_active()) || !gesture_.begin("Edit Audio FX") ||
      !gesture_.check(editor_.images.edit_audio_fx(addresses(index, member), value, true))) return;
  if (finish) gesture_.commit();
  else { refresh(); preview_(); }
}

void AudioFxControls::enable_row(int index, const QString& label, QBoxLayout* target, const std::string& member) {
  auto* field = new MixedStateCheckBox(label, this, true);
  field->setObjectName(member != "enabled" ? QString("audioFx_%1_0").arg(QString::fromStdString(member))
                       : index < 0 ? QString("audioFxEnabled") : QString("audioFxEffectEnabled%1").arg(index));
  (void)bindings_.leading(editor_, field, {.animatable=true,
      .addresses=[this, index, member] { return addresses(index, member); }}, changed_, error_, this);
  connect(field, &QCheckBox::checkStateChanged, this, [this, index, member](Qt::CheckState state) {
    if (state != Qt::PartiallyChecked) submit(index, member, state == Qt::Checked, true);
  });
  (target ? target : layout_)->addWidget(field);
  refresh_.bind_sampled([this, field, index, member] {
    std::optional<bool> common; bool mixed{};
    for (const auto& address : addresses(index, member)) {
      const auto binding = core::bind_authored_property(address.property);
      const auto value = binding.property->read(binding, editor_.session.displayed_document(), address.owner);
      if (!value) continue;
      const auto enabled = std::get<bool>(*value);
      if (common && *common != enabled) mixed = true;
      common = enabled;
    }
    const QSignalBlocker blocker(field);
    field->setCheckState(mixed || !common ? Qt::PartiallyChecked : *common ? Qt::Checked : Qt::Unchecked);
  });
}

void AudioFxControls::gain_row(int index) {
  auto* row = ui::make_numeric_field("Gain", 0., {.object_name=QString("audioFxGain%1").arg(index),
      .minimum=core::kAudioGainFloor, .maximum=24., .decimals=2, .step=1., .suffix=" dB",
      .special_value_text=QString::fromUtf8("−∞")}, this);
  auto* field = row->editor();
  (void)bindings_.leading(editor_, field, {.animatable=true,
      .addresses=[this, index] { return addresses(index, "gain"); }}, changed_, error_, this);
  connect(field, &QDoubleSpinBox::valueChanged, this, [this, field, index](double value) {
    if (!refreshing_) field->setSpecialValueText(QString::fromUtf8("−∞"));
    submit(index, "gain", value, false);
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { if (gesture_) gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  layout_->addWidget(row);
  refresh_.bind_sampled([this, field, index] {
    show_component_numeric_mixed(*field, editor_.session.displayed_document(), addresses(index, "gain"));
    if (!field->property("vectoMixed").toBool()) field->setSpecialValueText(QString::fromUtf8("−∞"));
  });
}

void AudioFxControls::number_row(const core::AudioFxNumberSpec& spec, const QString& caption, bool integer) {
  const auto member = std::string(spec.member);
  const auto label = caption.isEmpty() ? QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size())) : caption;
  const auto units = QString::fromUtf8(spec.units.data(), qsizetype(spec.units.size()));
  auto* row = ui::make_numeric_field(label, spec.default_value, {.object_name=QString("audioFx_%1_0").arg(QString::fromStdString(member)),
      .minimum=spec.minimum, .maximum=spec.maximum, .decimals=integer ? 0 : spec.increment < 1 ? 2 : 1, .step=spec.increment,
      .suffix=units.isEmpty() ? QString{} : units == "deg" ? QString(QChar(0x00B0)) : units.startsWith(':') ? units : " " + units}, this);
  auto* field = row->editor();
  (void)bindings_.leading(editor_, field, {.animatable=true,
      .addresses=[this, member] { return addresses(0, member); }}, changed_, error_, this);
  connect(field, &QDoubleSpinBox::valueChanged, this, [this, member, integer](double value) {
    if (integer) submit(0, member, std::int64_t(std::lround(value)), false);
    else submit(0, member, value, false);
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { if (gesture_) gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  layout_->addWidget(row);
  refresh_.bind_sampled([this, field, member] {
    show_component_numeric_mixed(*field, editor_.session.displayed_document(), addresses(0, member));
  });
}

void AudioFxControls::mode_row(const QString& caption, const std::string& member, std::span<const std::string_view> labels) {
  auto* mode = new QComboBox(this);
  mode->setObjectName(QString("audioFx_%1_0").arg(QString::fromStdString(member)));
  mode->setAccessibleName(caption);
  mode->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) mode->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  (void)bindings_.leading(editor_, mode, {.animatable=true,
      .addresses=[this, member] { return addresses(0, member); }}, changed_, error_, this);
  connect(mode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, member](int index) {
    if (index >= 0) submit(0, member, std::int64_t(index), true);
  });
  auto* row = new QWidget(this);
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0); row_layout->setSpacing(5);
  auto* text = new QLabel(caption, row); text->setBuddy(mode);
  row_layout->addWidget(text); row_layout->addWidget(mode, 1);
  layout_->addWidget(row);
  refresh_.bind_sampled([this, mode, member] {
    std::optional<std::int64_t> common; bool mixed{};
    for (const auto& address : addresses(0, member)) {
      const auto binding = core::bind_authored_property(address.property);
      const auto value = binding.property->read(binding, editor_.session.displayed_document(), address.owner);
      if (!value) continue;
      const auto index = std::get<std::int64_t>(*value);
      if (common && *common != index) mixed = true;
      common = index;
    }
    const QSignalBlocker blocker(mode);
    mode->setProperty("vectoMixed", mixed);
    mode->setCurrentIndex(mixed || !common ? -1 : int(*common));
  });
}

// One section per EQ band (Enabled, Type, Frequency, Gain, Q), then the output stage.
void AudioFxControls::eq_rows() {
  const auto numbers = core::audio_fx_numbers(core::AudioEffectKind::eq);
  for (std::size_t band = 0; band < core::kAudioEqBandCount; ++band) {
    const auto prefix = std::string(core::kAudioEqBandPrefixes[band]);
    layout_->addWidget(new AttributeGroupTitle(QString("Band %1").arg(band + 1), this));
    enable_row(0, "Enabled", nullptr, prefix + "enabled");
    mode_row("Type", prefix + "type", core::kAudioEqTypeLabels);
    for (const auto& spec : numbers) {
      if (!spec.member.starts_with(prefix)) continue;
      // Shown under its band heading, so "Band 1 Frequency" reads as "Frequency".
      auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
      label.remove(QRegularExpression(QStringLiteral("^Band \\d+ ")));
      number_row(spec, label);
    }
  }
  layout_->addWidget(new AttributeGroupTitle("Output", this));
  for (const auto& spec : numbers) if (!spec.member.starts_with("band")) number_row(spec);
}

// Wah groups its controls by the Mode that uses them; Mode is keyable, so every group stays
// listed rather than rows appearing and disappearing during playback.
void AudioFxControls::wah_rows() {
  mode_row("Mode", "wah.mode", core::kAudioWahModeLabels);
  const auto numbers = core::audio_fx_numbers(core::AudioEffectKind::wah);
  const auto section = [&](const QString& title, std::initializer_list<std::string_view> members) {
    layout_->addWidget(new AttributeGroupTitle(title, this));
    for (const auto member : members)
      for (const auto& spec : numbers) if (spec.member == member) number_row(spec);
  };
  section("Sweep", {"wah.low_frequency", "wah.high_frequency", "wah.resonance"});
  section("Manual", {"wah.position"});
  section("LFO", {"wah.rate", "wah.depth", "wah.stereo_phase"});
  section("Envelope", {"wah.sensitivity", "wah.attack", "wah.release"});
  section("Output", {"wah.mix"});
}

void AudioFxControls::compressor_rows() {
  const auto numbers = core::audio_fx_numbers(core::AudioEffectKind::compressor);
  const auto rows = [&](std::initializer_list<std::string_view> members) {
    for (const auto member : members)
      for (const auto& spec : numbers) if (spec.member == member) number_row(spec);
  };
  rows({"compressor.threshold", "compressor.ratio", "compressor.knee", "compressor.attack", "compressor.release"});
  layout_->addWidget(new AttributeGroupTitle("Detection", this));
  mode_row("Detection", "compressor.detection", core::kAudioCompressorDetectionLabels);
  enable_row(0, "Stereo Link", nullptr, "compressor.stereo_link");
  layout_->addWidget(new AttributeGroupTitle("Output", this));
  rows({"compressor.makeup", "compressor.mix"});
}

// Time applies while Sync is off and Division while it is on; both stay listed because Sync
// is keyable.
void AudioFxControls::delay_rows() {
  const auto numbers = core::audio_fx_numbers(core::AudioEffectKind::delay);
  const auto rows = [&](std::initializer_list<std::string_view> members) {
    for (const auto member : members)
      for (const auto& spec : numbers) if (spec.member == member) number_row(spec);
  };
  rows({"delay.time"});
  enable_row(0, "Sync", nullptr, "delay.sync");
  mode_row("Division", "delay.division", core::kAudioDelayDivisionLabels);
  layout_->addWidget(new AttributeGroupTitle("Feedback", this));
  rows({"delay.feedback", "delay.high_cut"});
  enable_row(0, "Ping-Pong", nullptr, "delay.ping_pong");
  layout_->addWidget(new AttributeGroupTitle("Output", this));
  rows({"delay.mix"});
}

// Bits applies to Bit Crush and Rate to Rate Reduction; both stay listed because Type is keyable.
void AudioFxControls::distortion_rows() {
  mode_row("Type", "distortion.type", core::kAudioDistortionTypeLabels);
  const auto numbers = core::audio_fx_numbers(core::AudioEffectKind::distortion);
  const auto rows = [&](std::initializer_list<std::string_view> members) {
    for (const auto member : members)
      for (const auto& spec : numbers) if (spec.member == member) number_row(spec);
  };
  rows({"distortion.drive", "distortion.bias", "distortion.tone", "distortion.bits", "distortion.rate"});
  layout_->addWidget(new AttributeGroupTitle("Output", this));
  rows({"distortion.output", "distortion.mix"});
}

// The Mode shared by the targeted Chorus effects at the current frame; mixed modes have none.
std::optional<core::AudioChorusMode> AudioFxControls::chorus_mode() const {
  std::optional<core::AudioChorusMode> common;
  for (const auto& address : addresses(0, "chorus.mode")) {
    const auto binding = core::bind_authored_property(address.property);
    const auto value = binding.property->read(binding, editor_.session.displayed_document(), address.owner);
    if (!value) continue;
    const auto mode = static_cast<core::AudioChorusMode>(std::get<std::int64_t>(*value));
    if (common && *common != mode) return std::nullopt;
    common = mode;
  }
  return common;
}

// Ranges and reset defaults follow the active Mode (Flanger delays are far shorter than
// Chorus ones); mixed Modes fall back to the union ranges.
void AudioFxControls::chorus_rows() {
  mode_row("Mode", "chorus.mode", core::kAudioChorusModeLabels);
  auto* presets = new QPushButton("Presets", this);
  presets->setObjectName("audioFxChorusPresets");
  bind_attribute_help(presets);
  auto* menu = new QMenu(presets);
  for (std::size_t preset = 0; preset < core::kAudioChorusPresets.size(); ++preset) {
    const auto name = core::kAudioChorusPresets[preset].name;
    if (preset > 0 && core::kAudioChorusPresets[preset].parameters.mode != core::kAudioChorusPresets[preset - 1].parameters.mode)
      menu->addSeparator();
    menu->addAction(QString::fromUtf8(name.data(), qsizetype(name.size())), this, [this, preset] {
      command(editor_.images.apply_audio_chorus_preset(targets(0), preset));
    });
  }
  presets->setMenu(menu);
  layout_->addWidget(presets);
  const auto mode = chorus_mode();
  const auto numbers = mode ? core::audio_chorus_numbers(*mode) : core::audio_fx_numbers(core::AudioEffectKind::chorus);
  for (const std::string_view member : {"chorus.rate", "chorus.depth", "chorus.delay", "chorus.feedback",
                                         "chorus.voices", "chorus.spread", "chorus.mix"}) {
    if (member == "chorus.voices" && mode == core::AudioChorusMode::flanger) continue;  // Flanger uses one voice
    if (member == "chorus.mix") layout_->addWidget(new AttributeGroupTitle("Output", this));
    for (const auto& spec : numbers) if (spec.member == member) number_row(spec, {}, member == "chorus.voices");
  }
}

// Rate applies while Sync is off, Division while it is on, Stereo Phase only to Tremolo; all
// stay listed because Mode and Sync are keyable.
void AudioFxControls::tremolo_rows() {
  mode_row("Mode", "tremolo.mode", core::kAudioTremoloModeLabels);
  mode_row("Shape", "tremolo.shape", core::kAudioTremoloShapeLabels);
  const auto numbers = core::audio_fx_numbers(core::AudioEffectKind::tremolo);
  const auto rows = [&](std::initializer_list<std::string_view> members) {
    for (const auto member : members)
      for (const auto& spec : numbers) if (spec.member == member) number_row(spec);
  };
  rows({"tremolo.rate"});
  enable_row(0, "Sync", nullptr, "tremolo.sync");
  mode_row("Division", "tremolo.division", core::kAudioDelayDivisionLabels);
  rows({"tremolo.depth"});
  layout_->addWidget(new AttributeGroupTitle("Phase", this));
  rows({"tremolo.phase", "tremolo.stereo_phase"});
}

void AudioFxControls::phaser_rows() {
  mode_row("Stages", "phaser.stages", core::kAudioPhaserStageLabels);
  const auto numbers = core::audio_fx_numbers(core::AudioEffectKind::phaser);
  const auto rows = [&](std::initializer_list<std::string_view> members) {
    for (const auto member : members)
      for (const auto& spec : numbers) if (spec.member == member) number_row(spec);
  };
  rows({"phaser.rate"});
  enable_row(0, "Sync", nullptr, "phaser.sync");
  mode_row("Division", "phaser.division", core::kAudioDelayDivisionLabels);
  rows({"phaser.depth"});
  layout_->addWidget(new AttributeGroupTitle("Sweep", this));
  rows({"phaser.low_frequency", "phaser.high_frequency", "phaser.feedback", "phaser.stereo_phase"});
  layout_->addWidget(new AttributeGroupTitle("Output", this));
  rows({"phaser.mix"});
}

// Vibrato is 100 % wet by design, so it has no Mix.
void AudioFxControls::vibrato_rows() {
  const auto numbers = core::audio_fx_numbers(core::AudioEffectKind::vibrato);
  const auto rows = [&](std::initializer_list<std::string_view> members) {
    for (const auto member : members)
      for (const auto& spec : numbers) if (spec.member == member) number_row(spec);
  };
  rows({"vibrato.rate"});
  enable_row(0, "Sync", nullptr, "vibrato.sync");
  mode_row("Division", "vibrato.division", core::kAudioDelayDivisionLabels);
  rows({"vibrato.depth"});
  mode_row("Shape", "vibrato.shape", core::kAudioVibratoShapeLabels);
  rows({"vibrato.stereo_phase"});
}

void AudioFxControls::gate_rows() {
  const auto numbers = core::audio_fx_numbers(core::AudioEffectKind::gate);
  const auto rows = [&](std::initializer_list<std::string_view> members) {
    for (const auto member : members)
      for (const auto& spec : numbers) if (spec.member == member) number_row(spec);
  };
  rows({"gate.threshold", "gate.range", "gate.hysteresis"});
  layout_->addWidget(new AttributeGroupTitle("Timing", this));
  rows({"gate.attack", "gate.hold", "gate.release"});
}

void AudioFxControls::reverb_rows() {
  for (const auto& spec : core::audio_fx_numbers(core::AudioEffectKind::reverb)) {
    if (spec.member == "reverb.width") layout_->addWidget(new AttributeGroupTitle("Output", this));
    number_row(spec);
  }
}

std::optional<core::AudioEffectKind> AudioFxControls::selected_kind() const {
  std::optional<core::AudioEffectKind> kind;
  for (const auto& ref : targets(0)) {
    const auto* tag = core::audio_fx_tag(editor_.session.document(), ref);
    if (!tag) continue;
    const auto& effects = core::audio_fx_definition(editor_.session.document(), tag->id)->audio_fx->effects;
    const auto found = std::ranges::find(effects, ref.effect, &core::AudioEffect::id);
    if (found == effects.end()) continue;
    if (kind && *kind != found->kind) return std::nullopt;
    kind = found->kind;
  }
  return kind;
}

void AudioFxControls::refresh() {
  if (gesture_ && editor_.session.transaction_active()) return;
  gesture_.release();
  refreshing_ = true;
  auto selection = rows_.empty() ? editor_.images.selected_audio_fx() : rows_;
  if (selection.empty()) for (const auto& owner : editor_.images.audio_fx_owners()) {
    for (const auto& chain : core::audio_fx_chains(editor_.session.document(), owner)) selection.push_back({owner, {}, chain});
  }
  effect_page_ = !selection.empty() && !selection.front().effect.empty();
  std::vector<std::string> structure;
  for (const auto& ref : selection) {
    const auto* tag = core::audio_fx_tag(editor_.session.document(), ref);
    structure.push_back(ref.owner.text()); structure.push_back(ref.effect.text());
    if (!tag) continue;
    structure.push_back(tag->id.text());
    for (const auto& effect : core::audio_fx_definition(editor_.session.document(), tag->id)->audio_fx->effects)
      structure.push_back(effect.id.text());
  }
  setVisible(!selection.empty());
  if (effect_page_ && selected_kind() == core::AudioEffectKind::chorus)
    structure.push_back(std::to_string(chorus_mode() ? int(*chorus_mode()) : -1));
  if (refresh_.update(editor_, {}, std::move(structure), true)) {
    bindings_.refresh(); refreshing_ = false; return;
  }
  while (auto* item = layout_->takeAt(0)) { delete item->widget(); delete item; }
  bindings_ = {};
  if (selection.empty()) { refreshing_ = false; return; }
  if (!effect_page_) { refreshing_ = false; return; }
  // Mixed kinds share only Enabled.
  const auto kind = selected_kind();
  layout_->addWidget(new AttributeGroupTitle(kind ? audio_effect_name(*kind) : QStringLiteral("Audio Effects"), this));
  enable_row(0, "Enabled");
  if (kind == core::AudioEffectKind::gain) gain_row(0);
  else if (kind == core::AudioEffectKind::eq) eq_rows();
  else if (kind == core::AudioEffectKind::wah) wah_rows();
  else if (kind == core::AudioEffectKind::compressor) compressor_rows();
  else if (kind == core::AudioEffectKind::delay) delay_rows();
  else if (kind == core::AudioEffectKind::reverb) reverb_rows();
  else if (kind == core::AudioEffectKind::distortion) distortion_rows();
  else if (kind == core::AudioEffectKind::chorus) chorus_rows();
  else if (kind == core::AudioEffectKind::tremolo) tremolo_rows();
  else if (kind == core::AudioEffectKind::phaser) phaser_rows();
  else if (kind == core::AudioEffectKind::vibrato) vibrato_rows();
  else if (kind == core::AudioEffectKind::gate) gate_rows();
  else if (kind) {
    if (kind == core::AudioEffectKind::filter) mode_row("Mode", "mode", core::kAudioFilterModeLabels);
    for (const auto& spec : core::audio_fx_numbers(*kind)) number_row(spec);
  }
  layout_->addStretch();
  bindings_.refresh(); refreshing_ = false;
}

namespace {
core::AudioFxSelection audio_row_ref(const QListWidgetItem* row) {
  return {core::Uuid{row->data(Qt::UserRole + 1).toString().toStdString()},
      row->data(Qt::UserRole).toString() == "effect" ? core::Uuid{row->data(Qt::UserRole + 3).toString().toStdString()} : core::Uuid{},
      core::Uuid{row->data(Qt::UserRole + 5).toString().toStdString()}};
}
}

void Slice005Controls::setup_audio_mode(QVBoxLayout* root) {
  for (auto* control : {add_fill_, add_stroke_}) control->hide();
  add_style_->setText("Add Chain");
  bind_attribute_help(add_style_, "audioFxAddChain");
  bind_attribute_help(unique_, "audioFxMakeUnique");
  connect(add_style_, &QPushButton::clicked, this, [this] {
    // The new chain is selected and highlighted; the list keeps every chain.
    const auto result = editor_.images.add_audio_fx();
    if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  });
  connect(unique_, &QPushButton::clicked, this, [this] {
    std::vector<core::AudioFxSelection> refs;
    for (const auto* row : rows_->selectedItems()) refs.push_back(audio_row_ref(row));
    const auto result = editor_.images.make_audio_fx_unique(refs);
    if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
  });
  add_fx_->setText("Add Audio FX");
  add_fx_->setToolTip("Add to the selected chain; otherwise choose a target chain in this menu");
  add_fx_->menu()->clear();
  connect(add_fx_->menu(), &QMenu::aboutToShow, this, [this] {
    auto& menu = *add_fx_->menu(); menu.clear();
    std::vector<core::AudioFxSelection> refs;
    for (const auto* row : rows_->selectedItems()) refs.push_back(audio_row_ref(row));
    if (!refs.empty()) {
      populate_audio_effect_menu(menu, this, editor_, changed_, failed_, [refs] { return refs; });
      return;
    }
    for (const auto& owner : editor_.images.audio_fx_owners()) {
      const auto& document = editor_.session.document();
      for (const auto& chain : core::audio_fx_chains(document, owner)) {
        const auto* definition = core::audio_fx_definition(document, chain);
        auto* target = menu.addMenu(QString::fromStdString(std::string(document.name_of(owner)) + " / " + definition->name));
        populate_audio_effect_menu(*target, this, editor_, changed_, failed_, [owner, chain] {
          return std::vector<core::AudioFxSelection>{{owner, {}, chain}};
        });
      }
    }
    if (menu.isEmpty()) populate_audio_effect_menu(menu, this, editor_, changed_, failed_);
  });
  audio_parameters_ = new AudioFxControls(editor_, changed_, previewed_, failed_);
  audio_parameters_->hide();
  root->addWidget(audio_parameters_);
  root->addStretch(1);
  // Selecting a row only targets Add Audio FX and Make Unique; it never changes the
  // inspected selection, so the other chains stay listed.
  connect(rows_, &QListWidget::itemSelectionChanged, this, [this] {
    if (!refreshing_) unique_->setEnabled(!rows_->selectedItems().empty());
  });
  connect(rows_, &QListWidget::customContextMenuRequested, this, [this](QPoint point) {
    auto* row = rows_->itemAt(point);
    if (!row) return;
    std::vector<core::AudioFxSelection> refs;
    for (const auto* selected : rows_->selectedItems()) refs.push_back(audio_row_ref(selected));
    if (refs.empty()) refs.push_back(audio_row_ref(row));
    show_audio_fx_menu(this, rows_->viewport()->mapToGlobal(point), editor_, std::move(refs), false, changed_, failed_);
  });
  rows_->effectsDropRequested = [this](QListWidgetItem* target, bool after, bool, bool copy) {
    const auto* source = rows_->currentItem();
    if (!source || source->data(Qt::UserRole).toString() != "effect") return false;
    const auto ref = audio_row_ref(source);
    const auto destination = target ? audio_row_ref(target) : ref;
    core::Uuid before;
    if (target && target->data(Qt::UserRole).toString() == "effect") {
      before = audio_row_ref(target).effect;
      if (after) {
        const auto& effects = core::audio_fx_definition(editor_.session.document(), destination.chain)->audio_fx->effects;
        const auto found = std::ranges::find(effects, before, &core::AudioEffect::id);
        before = std::next(found) == effects.end() ? core::Uuid{} : std::next(found)->id;
      }
    }
    QTimer::singleShot(0, this, [this, ref, destination, before, copy] {
      const auto result = editor_.images.transfer_audio_effect(ref, destination, before, copy);
      if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
    });
    return true;
  };
}

void Slice005Controls::inspect_audio_row(QListWidgetItem* row) {
  if (refreshing_ || !row) return;
  const auto result = editor_.images.select_audio_fx({audio_row_ref(row)});
  if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}

void Slice005Controls::refresh_audio_mode() {
  refreshing_ = true;
  const QSignalBlocker blocker(rows_);
  std::vector<core::AudioFxSelection> previous;
  for (const auto* row : rows_->selectedItems()) previous.push_back(audio_row_ref(row));
  const auto selected = editor_.images.selected_audio_fx();
  rows_->clear();
  const auto owners = editor_.images.audio_fx_owners();
  add_fx_->setEnabled(!owners.empty());
  for (const auto& owner : owners) {
    const auto& document = editor_.session.displayed_document();
    for (const auto& chain : core::audio_fx_chains(document, owner)) {
      // Every chain of the inspected clips stays listed; a selected chain is only highlighted.
      const auto* tag = document.appearance.find_style_tag(chain);
      const auto* definition = core::audio_fx_definition(document, chain);
      if (rows_->count()) rows_->addStyleDivider();
      const auto append = [&](const QString& name, const QString& kind, const core::Uuid& id, bool enabled, int depth) {
        auto* row = new QListWidgetItem(rows_);
        AppearanceRowsList::setRowPresentation(row, name, kind == "effect" ? "fx" : "layers", depth, enabled);
        row->setData(Qt::UserRole, kind);
        row->setData(Qt::UserRole + 1, QString::fromStdString(owner.text()));
        row->setData(Qt::UserRole + 3, QString::fromStdString(id.text()));
        row->setData(Qt::UserRole + 5, QString::fromStdString(chain.text()));
        const auto& selection = selected.empty() ? previous : selected;
        if (std::ranges::find(selection, audio_row_ref(row)) != selection.end())
          rows_->setCurrentItem(row, QItemSelectionModel::Select);
      };
      append(QString::fromStdString(definition->name), "tag", chain, tag->enabled, 0);
      for (const auto& effect : definition->audio_fx->effects) append(audio_effect_name(effect.kind), "effect", effect.id, effect.enabled, 1);
    }
  }
  resize_rows_to_contents();
  rows_->syncRowControls();
  const bool effect_page = !selected.empty() && !selected.front().effect.empty();
  stack_controls_->setVisible(!effect_page);
  unique_->setEnabled(!rows_->selectedItems().empty());
  // Like a selected Style tag, a selected chain shows only its list; its Enabled
  // lives in the Object Manager enable column. Parameters belong to effect selections.
  if (effect_page) audio_parameters_->set_rows(selected);
  audio_parameters_->setVisible(effect_page);
  refreshing_ = false;
}
} // namespace vecto::ui::windows
