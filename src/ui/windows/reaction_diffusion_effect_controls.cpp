#include "reaction_diffusion_effect_controls.hpp"

#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
#include "reaction_diffusion_pattern_map.hpp"
#include "../numeric_field_factory.hpp"
#include "../../renderer/reaction_diffusion_live.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

#include <chrono>
#include <cmath>
#include <map>

namespace vecto::ui::windows {
namespace {

QString tooltip(std::string_view property) {
  return attribute_tooltip(QStringLiteral("effect.item.") + QString::fromUtf8(property.data(), qsizetype(property.size())));
}

// Feed and Kill as the fields show them, so a map drag never stores hidden digits.
double rounded_rate(double value) {
  return std::round(value * 1e5) / 1e5;
}

std::optional<core::ReactionDiffusionMapPoint> shared_point(const auto& entries, bool second) {
  const auto rates = [second](const core::ReactionDiffusionSettings& s) {
    return second ? core::ReactionDiffusionRates{s.feed_b, s.kill_b} : core::ReactionDiffusionRates{s.feed, s.kill};
  };
  const auto first = rates(entries.front().settings);
  for (const auto& entry : entries) {
    if (rates(entry.settings) != first) return std::nullopt;
  }
  return core::reaction_diffusion_map_point(first);
}

bool live(const core::ReactionDiffusionSettings& s) {
  return s.mode == core::ReactionDiffusionMode::live;
}

} // namespace

ReactionDiffusionEffectControls::ReactionDiffusionEffectControls(core::EditorServices& editor,
    SelectionProvider selected, std::function<void()> changed, std::function<void()> previewed,
    std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("ReactionDiffusionEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);
  auto* mode = add_choice("Mode", "mode", core::kReactionDiffusionModeLabels,
      &core::ReactionDiffusionSettings::mode, &core::ReactionDiffusionPatch::mode);
  std::map<std::string_view, QWidget*> rows;
  for (const auto& spec : core::kReactionDiffusionParameters) rows.emplace(spec.property, add_numeric(spec));
  auto* map = add_pattern_map();
  auto* seed = add_seed_row();
  auto* controls = add_live_row();
  auto* frozen = add_choice("When Frozen", "frozen_playback", core::kReactionDiffusionFrozenLabels,
      &core::ReactionDiffusionSettings::frozen_playback, &core::ReactionDiffusionPatch::frozen_playback);
  status_ = new QLabel(this);
  status_->setObjectName("reaction_diffusion.status");
  status_->setWordWrap(true);
  status_->setEnabled(false);
  // Arrange the rows: mode, pattern, growth, then what seeds it.
  while (auto* item = layout_->takeAt(0)) delete item;
  const auto pair = [&](std::string_view first, std::string_view second) {
    auto* a = rows.at(first);
    auto* b = rows.at(second);
    layout_->addWidget(a);
    layout_->addWidget(b);
    pair_property_rows(layout_, a, b);
  };
  layout_->addWidget(mode);
  layout_->addWidget(map);
  pair("reaction_diffusion.feed", "reaction_diffusion.kill");
  pair("reaction_diffusion.feed_b", "reaction_diffusion.kill_b");
  layout_->addWidget(rows.at("reaction_diffusion.mix"));
  auto* growth = new AttributeGroupTitle("Growth", this);
  growth->setObjectName("reaction_diffusion.growthSection");
  layout_->addWidget(growth);
  layout_->addWidget(rows.at("reaction_diffusion.scale"));
  pair("reaction_diffusion.speed", "reaction_diffusion.spread");
  layout_->addWidget(rows.at("reaction_diffusion.evolution"));
  layout_->addWidget(controls);
  layout_->addWidget(frozen);
  layout_->addWidget(status_);
  layout_->addWidget(seed);
  // Live and Timeline each show only their own controls; Speed drives both.
  when(rows.at("reaction_diffusion.spread"), live);
  when(controls, live);
  when(status_, live);
  when(frozen, [](const auto& s) { return live(s) && s.frozen; });
  when(rows.at("reaction_diffusion.evolution"), [](const auto& s) { return !live(s); });
  hide();
}

ReactionDiffusionEffectControls::~ReactionDiffusionEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

void ReactionDiffusionEffectControls::when(QWidget* row, Applies applies) {
  visibility_.emplace_back(row, std::move(applies));
}

QWidget* ReactionDiffusionEffectControls::add_numeric(const core::ReactionDiffusionParameter& spec) {
  const auto label = QString::fromUtf8(spec.label.data(), qsizetype(spec.label.size()));
  const std::string id(spec.property);
  auto* wrapper = ui::make_numeric_field(label, core::ReactionDiffusionSettings{}.*spec.member * spec.display_scale,
      {.accessible_name = QStringLiteral("Reaction Diffusion ") + label,
       .minimum = spec.minimum * spec.display_scale,
       .maximum = spec.maximum * spec.display_scale,
       .decimals = spec.decimals,
       .step = spec.scrub_step,
       .suffix = spec.display_scale == 100 ? QStringLiteral(" %") : QString{}},
      this);
  auto* field = wrapper->editor();
  field->setToolTip(tooltip(spec.property));
  bind(field, id);
  updates_.push_back([field, spec](const Entries& entries) {
    const double first = entries.front().settings.*spec.member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; });
    set_numeric_mixed(*field, mixed, first * spec.display_scale);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, spec](double value) {
    if (refreshing_ || !begin_gesture("Edit Reaction Diffusion")) return;
    core::ReactionDiffusionPatch patch;
    patch.*spec.patch = value / spec.display_scale;
    preview(patch);
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  layout_->addWidget(wrapper);
  return wrapper;
}

QWidget* ReactionDiffusionEffectControls::add_pattern_map() {
  using Ring = ReactionDiffusionPatternMap::Ring;
  ReactionDiffusionPatternMap::Callbacks callbacks;
  callbacks.begin = [this](Ring) { return !refreshing_ && begin_gesture("Edit Reaction Diffusion Pattern"); };
  callbacks.preview = [this](Ring ring, core::ReactionDiffusionMapPoint point) {
    const auto rates = core::reaction_diffusion_rates(point);
    core::ReactionDiffusionPatch patch;
    const double feed = rounded_rate(rates.feed);
    const double kill = rounded_rate(rates.kill);
    if (ring == Ring::a) {
      patch.feed = feed;
      patch.kill = kill;
    } else {
      patch.feed_b = feed;
      patch.kill_b = kill;
    }
    preview(patch);
    // The inspector refresh waits for the gesture; move the dragged ring now.
    if (gesture_start_.empty()) return;
    auto settings = gesture_start_.front().settings;
    core::apply_reaction_diffusion_patch(settings, patch);
    map_->setPoints(core::reaction_diffusion_map_point({settings.feed, settings.kill}),
        core::reaction_diffusion_map_point({settings.feed_b, settings.kill_b}));
  };
  callbacks.commit = [this] { gesture_.commit(); };
  callbacks.cancel = [this] { gesture_.cancel(); };
  map_ = new ReactionDiffusionPatternMap(std::move(callbacks), this);
  map_->setToolTip(attribute_tooltip(QStringLiteral("effect.item.reaction_diffusion.pattern_map")));
  updates_.push_back([this](const Entries& entries) {
    map_->setPoints(shared_point(entries, false), shared_point(entries, true));
  });
  layout_->addWidget(map_);
  return map_;
}

template <class T, std::size_t N>
QWidget* ReactionDiffusionEffectControls::add_choice(const char* caption, const char* name,
    const std::array<std::string_view, N>& labels, T core::ReactionDiffusionSettings::* member,
    std::optional<T> core::ReactionDiffusionPatch::* edit, QHBoxLayout** layout) {
  const std::string id = std::string("reaction_diffusion.") + name;
  auto* row = new QWidget(this);
  row->setObjectName(QString::fromStdString(id + ".row"));
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(5);
  auto* combo = new QComboBox(row);
  combo->setAccessibleName(QStringLiteral("Reaction Diffusion ") + caption);
  combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) combo->addItem(QString::fromUtf8(label.data(), qsizetype(label.size())));
  combo->setToolTip(tooltip(id));
  bind(combo, id);
  updates_.push_back([combo, member](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(combo);
    combo->setProperty("vectoMixed", mixed);
    combo->setCurrentIndex(mixed ? -1 : int(first));
  });
  const auto submit = [this, edit](T value) {
    core::ReactionDiffusionPatch patch;
    patch.*edit = value;
    apply_discrete(patch);
  };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [submit](int index) {
    if (index >= 0) submit(static_cast<T>(index));
  });
  bind_property_default(combo, core::ReactionDiffusionSettings{}.*member, submit);
  auto* label = new QLabel(caption, row);
  label->setBuddy(combo);
  row_layout->addWidget(label);
  row_layout->addWidget(combo, 1);
  layout_->addWidget(row);
  if (layout) *layout = row_layout;
  return row;
}

QWidget* ReactionDiffusionEffectControls::add_seed_row() {
  QHBoxLayout* row_layout{};
  auto* row = add_choice("Seed", "seed", core::kReactionDiffusionSeedLabels,
      &core::ReactionDiffusionSettings::seed, &core::ReactionDiffusionPatch::seed, &row_layout);
  auto* keep = new MixedStateCheckBox("Keep Source", row, false);
  keep->setAccessibleName("Reaction Diffusion Keep Source");
  keep->setToolTip(tooltip("reaction_diffusion.keep_source"));
  bind(keep, "reaction_diffusion.keep_source");
  updates_.push_back([keep](const Entries& entries) {
    const bool first = entries.front().settings.keep_source;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.keep_source != first; });
    const QSignalBlocker blocker(keep);
    keep->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  const auto set_keep = [this](bool value) {
    core::ReactionDiffusionPatch patch;
    patch.keep_source = value;
    apply_discrete(patch);
  };
  connect(keep, &QCheckBox::checkStateChanged, this, [this, set_keep](Qt::CheckState state) {
    if (!refreshing_ && state != Qt::PartiallyChecked) set_keep(state == Qt::Checked);
  });
  bind_property_default(keep, false, set_keep);
  row_layout->addWidget(keep);
  return row;
}

// Pause, Restart, Freeze and Unfreeze: session controls of the running simulation,
// plus the undoable Freeze capture into the document.
QWidget* ReactionDiffusionEffectControls::add_live_row() {
  auto* row = new QWidget(this);
  row->setObjectName("reaction_diffusion.live.row");
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(5);
  const auto button = [&](const char* text, const char* name, const char* help) {
    auto* result = new QPushButton(text, row);
    result->setObjectName(name);
    result->setAccessibleName(QStringLiteral("Reaction Diffusion ") + text);
    bind_attribute_help(result, QString::fromLatin1(help), {}, text);
    result->setToolTip(attribute_tooltip(QString::fromLatin1(help)));
    row_layout->addWidget(result, 1);
    return result;
  };
  pause_ = button("Pause", "reaction_diffusion.pause", "effect.item.reaction_diffusion.pause");
  auto* restart = button("Restart", "reaction_diffusion.restart", "effect.item.reaction_diffusion.restart");
  auto* freeze_button = button("Freeze", "reaction_diffusion.freeze", "effect.item.reaction_diffusion.freeze");
  auto* unfreeze = button("Unfreeze", "reaction_diffusion.unfreeze", "effect.item.reaction_diffusion.unfreeze");
  connect(pause_, &QPushButton::clicked, this, [this] {
    const auto entries = targets();
    if (entries.empty()) return;
    const bool paused = !renderer::reaction_diffusion_paused(entries.front().selection.effect);
    for (const auto& t : entries) renderer::set_reaction_diffusion_paused(t.selection.effect, paused);
    refresh_values();
    previewed_();
  });
  connect(restart, &QPushButton::clicked, this, [this] {
    for (const auto& t : targets()) renderer::restart_reaction_diffusion(t.selection.effect);
    previewed_();
  });
  connect(freeze_button, &QPushButton::clicked, this, [this] { freeze(); });
  connect(unfreeze, &QPushButton::clicked, this, [this] {
    core::ReactionDiffusionPatch patch;
    patch.frozen = std::shared_ptr<const core::ReactionDiffusionFrozen>{};
    apply_discrete(patch);
  });
  updates_.push_back([this, unfreeze](const Entries& entries) {
    const bool paused = renderer::reaction_diffusion_paused(entries.front().selection.effect);
    pause_->setText(paused ? QStringLiteral("Play") : QStringLiteral("Pause"));
    unfreeze->setEnabled(std::ranges::any_of(entries, [](const auto& t) { return bool(t.settings.frozen); }));
    const auto& frozen = entries.front().settings.frozen;
    status_->setText(frozen
        ? QStringLiteral("Frozen at %1 steps: renders and exports show this capture.").arg(std::llround(frozen->steps))
        : QStringLiteral("Not frozen: renders and exports grow the pattern anew. Freeze keeps this result."));
  });
  layout_->addWidget(row);
  return row;
}

// The canvas reads each running simulation back once; one undo step stores them all.
void ReactionDiffusionEffectControls::freeze() {
  if (refreshing_) return;
  const auto entries = targets();
  if (entries.empty()) return;
  std::vector<std::pair<core::EffectSelection, std::shared_future<renderer::ReactionDiffusionCapture>>> pending;
  for (const auto& t : entries) {
    pending.emplace_back(t.selection, renderer::capture_reaction_diffusion(t.selection.effect));
  }
  previewed_();
  const auto ready = [&] {
    return std::ranges::all_of(pending, [](const auto& entry) {
      return entry.second.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    });
  };
  QElapsedTimer waited;
  waited.start();
  while (!ready() && waited.elapsed() < 3000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
  if (!ready()) {
    failed_(QStringLiteral("Freeze needs the effect running on the canvas"));
    return;
  }
  if (gesture_) gesture_.commit();
  if (!begin_gesture("Freeze Reaction Diffusion")) return;
  bool captured{};
  for (const auto& [selection, future] : pending) {
    const auto capture = future.get();
    if (!capture) continue;
    core::ReactionDiffusionPatch patch;
    patch.frozen = capture;
    core::EffectProperties properties;
    properties.reaction_diffusion = patch;
    if (!gesture_.check(editor_.effects.set_effect_properties({selection}, properties))) return;
    captured = true;
  }
  if (!captured) {
    gesture_.cancel();
    failed_(QStringLiteral("Nothing has grown yet to freeze"));
    return;
  }
  gesture_.commit();
}

bool ReactionDiffusionEffectControls::gestureActive() const {
  return static_cast<bool>(gesture_);
}

void ReactionDiffusionEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::reaction_diffusion;
  setVisible(active_);
  if (active_) refresh();
}

auto ReactionDiffusionEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::reaction_diffusion)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::reaction_diffusion) {
      result.push_back({t, found->reaction_diffusion});
    }
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> ReactionDiffusionEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) {
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  }
  return result;
}

void ReactionDiffusionEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field,
      {.animatable = true, .addresses = [this, property] { return addresses(property); }, .property = property},
      [this] {
        refresh();
        changed_();
      },
      failed_, this);
}

bool ReactionDiffusionEffectControls::begin_gesture(const char* label) {
  return gesture_.begin_effects(label, [this]() -> const Entries& { return gesture_start_ = targets(); });
}

void ReactionDiffusionEffectControls::preview(const core::ReactionDiffusionPatch& patch) {
  core::EffectProperties properties;
  properties.reaction_diffusion = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
}

void ReactionDiffusionEffectControls::apply_discrete(const core::ReactionDiffusionPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!begin_gesture("Edit Reaction Diffusion")) return;
  core::EffectProperties properties;
  properties.reaction_diffusion = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}

void ReactionDiffusionEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void ReactionDiffusionEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  for (const auto& [row, applies] : visibility_) {
    row->setVisible(std::ranges::all_of(entries, [&](const auto& t) { return applies(t.settings); }));
  }
  bindings_.refresh();
}

void ReactionDiffusionEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true;
  std::vector<std::string> structure;
  for (const auto& t : targets()) {
    structure.push_back(t.selection.definition.text());
    structure.push_back(t.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}

} // namespace vecto::ui::windows
