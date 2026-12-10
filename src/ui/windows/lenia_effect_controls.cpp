#include "lenia_effect_controls.hpp"

#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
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

QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), qsizetype(value.size()));
}

bool live(const core::LeniaSettings& s) {
  return s.mode == core::ReactionDiffusionMode::live;
}

// The Color Map preset matching every selected ramp (offsets and colors), if any.
const core::LeniaColorMap* matching_color_map(const auto& entries) {
  for (const auto& map : core::lenia_color_maps()) {
    const bool all = std::ranges::all_of(entries, [&](const auto& t) {
      if (t.stops.size() != map.stops.size()) return false;
      for (std::size_t index = 0; index < t.stops.size(); ++index) {
        const auto& stop = t.stops[index];
        const auto& expected = map.stops[index];
        // Stop colors are stored 0-1; the presets are 8-bit.
        if (std::abs(stop.offset - expected.offset) > 1e-6 || std::abs(stop.color.red * 255 - expected.r) > 0.5 ||
            std::abs(stop.color.green * 255 - expected.g) > 0.5 || std::abs(stop.color.blue * 255 - expected.b) > 0.5) {
          return false;
        }
      }
      return true;
    });
    if (all) return &map;
  }
  return nullptr;
}

} // namespace

LeniaEffectControls::LeniaEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed,
    QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("LeniaEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);
  QHBoxLayout* mode_layout{};
  auto* mode = add_choice("Mode", "mode", core::kReactionDiffusionModeLabels, &core::LeniaSettings::mode,
      &core::LeniaPatch::mode, &mode_layout);
  add_check(mode_layout, "Wrap Edges", "wrap_edges", &core::LeniaSettings::wrap_edges,
      &core::LeniaPatch::wrap_edges);
  std::map<std::string_view, QWidget*> rows;
  for (const auto& spec : core::kLeniaParameters) rows.emplace(spec.property, add_numeric(spec));
  for (const auto& spec : core::kLeniaIntegerParameters) rows.emplace(spec.property, add_integer(spec));
  QHBoxLayout* seed_layout{};
  auto* seed = add_choice("Seed", "seed", core::kLeniaSeedLabels, &core::LeniaSettings::seed,
      &core::LeniaPatch::seed, &seed_layout);
  add_check(seed_layout, "Keep Source", "keep_source", &core::LeniaSettings::keep_source,
      &core::LeniaPatch::keep_source);
  auto* flow_shape = add_choice("Flow Shape", "flow_shape", core::kSimulationFlowShapeLabels,
      &core::LeniaSettings::flow_shape, &core::LeniaPatch::flow_shape);
  auto* display = add_choice("Display", "display", core::kLeniaDisplayLabels, &core::LeniaSettings::display,
      &core::LeniaPatch::display);
  QHBoxLayout* alpha_layout{};
  auto* alpha = add_choice("Alpha", "alpha", core::kLeniaAlphaLabels, &core::LeniaSettings::alpha,
      &core::LeniaPatch::alpha, &alpha_layout);
  add_check(alpha_layout, "Source Colors", "source_colors", &core::LeniaSettings::source_colors,
      &core::LeniaPatch::source_colors);
  auto* color_map = add_color_map_row();
  auto* controls = add_live_row();
  auto* frozen = add_choice("When Frozen", "frozen_playback", core::kReactionDiffusionFrozenLabels,
      &core::LeniaSettings::frozen_playback, &core::LeniaPatch::frozen_playback);
  status_ = new QLabel(this);
  status_->setObjectName("lenia.status");
  status_->setWordWrap(true);
  status_->setEnabled(false);
  // Arrange the rows: rule, growth, seed, Fields, Flow, then display.
  while (auto* item = layout_->takeAt(0)) delete item;
  const auto pair = [&](std::string_view first, std::string_view second) {
    auto* a = rows.at(first);
    auto* b = rows.at(second);
    layout_->addWidget(a);
    layout_->addWidget(b);
    pair_property_rows(layout_, a, b);
  };
  const auto section = [&](const char* title, const char* name) {
    auto* header = new AttributeGroupTitle(title, this);
    header->setObjectName(name);
    layout_->addWidget(header);
  };
  layout_->addWidget(mode);
  pair("lenia.growth_center", "lenia.growth_width");
  pair("lenia.time_resolution", "lenia.rings");
  layout_->addWidget(rows.at("lenia.ring_1"));
  pair("lenia.ring_2", "lenia.ring_3");
  section("Growth", "lenia.growthSection");
  layout_->addWidget(rows.at("lenia.scale"));
  pair("lenia.speed", "lenia.spread");
  layout_->addWidget(rows.at("lenia.evolution"));
  layout_->addWidget(controls);
  layout_->addWidget(frozen);
  layout_->addWidget(status_);
  layout_->addWidget(seed);
  pair("lenia.seed_density", "lenia.seed_variation");
  section("Fields", "lenia.fieldsSection");
  pair("lenia.habitat", "lenia.kill");
  layout_->addWidget(rows.at("lenia.inject"));
  pair("lenia.crowding", "lenia.crowding_radius");
  section("Flow", "lenia.flowSection");
  layout_->addWidget(flow_shape);
  pair("lenia.flow_strength", "lenia.flow_angle");
  section("Display", "lenia.displaySection");
  layout_->addWidget(display);
  pair("lenia.range_start", "lenia.range_end");
  layout_->addWidget(rows.at("lenia.gamma"));
  layout_->addWidget(alpha);
  layout_->addWidget(color_map);
  // Live and Timeline each show only their own controls; Speed drives both.
  when(rows.at("lenia.spread"), [](const auto& s) { return live(s) && !s.wrap_edges; });
  when(controls, live);
  when(status_, live);
  when(frozen, [](const auto& s) { return live(s) && s.frozen; });
  when(rows.at("lenia.evolution"), [](const auto& s) { return !live(s); });
  // Ring heights past the ring count have no effect.
  when(rows.at("lenia.ring_2"), [](const auto& s) { return s.rings >= 2; });
  when(rows.at("lenia.ring_3"), [](const auto& s) { return s.rings >= 3; });
  when(color_map, [](const auto& s) { return !s.source_colors; });
  hide();
}

LeniaEffectControls::~LeniaEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

void LeniaEffectControls::when(QWidget* row, Applies applies) {
  visibility_.emplace_back(row, std::move(applies));
}

QWidget* LeniaEffectControls::add_numeric(const core::LeniaParameter& spec) {
  const auto label = text(spec.label);
  const std::string id(spec.property);
  QString suffix;
  if (spec.display_scale == 100) suffix = QStringLiteral(" %");
  if (spec.property == "lenia.flow_angle") suffix = QStringLiteral("°");
  auto* wrapper = ui::make_numeric_field(label, core::LeniaSettings{}.*spec.member * spec.display_scale,
      {.accessible_name = QStringLiteral("Lenia ") + label,
       .minimum = spec.minimum * spec.display_scale,
       .maximum = spec.maximum * spec.display_scale,
       .decimals = spec.decimals,
       .step = spec.scrub_step,
       .suffix = suffix},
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
    if (refreshing_ || !begin_gesture("Edit Lenia")) return;
    core::LeniaPatch patch;
    patch.*spec.patch = value / spec.display_scale;
    preview(patch);
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  layout_->addWidget(wrapper);
  return wrapper;
}

QWidget* LeniaEffectControls::add_integer(const core::LeniaIntegerParameter& spec) {
  const auto label = text(spec.label);
  const std::string id(spec.property);
  auto* wrapper = ui::make_numeric_field(label, double(core::LeniaSettings{}.*spec.member),
      {.accessible_name = QStringLiteral("Lenia ") + label,
       .minimum = double(spec.minimum),
       .maximum = double(spec.maximum),
       .decimals = 0,
       .step = 1},
      this);
  auto* field = wrapper->editor();
  field->setToolTip(tooltip(spec.property));
  bind(field, id);
  updates_.push_back([field, spec](const Entries& entries) {
    const int first = entries.front().settings.*spec.member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; });
    set_numeric_mixed(*field, mixed, double(first));
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, spec](double value) {
    if (refreshing_ || !begin_gesture("Edit Lenia")) return;
    core::LeniaPatch patch;
    patch.*spec.patch = int(std::lround(value));
    preview(patch);
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  layout_->addWidget(wrapper);
  return wrapper;
}

template <class T, std::size_t N>
QWidget* LeniaEffectControls::add_choice(const char* caption, const char* name,
    const std::array<std::string_view, N>& labels, T core::LeniaSettings::* member,
    std::optional<T> core::LeniaPatch::* edit, QHBoxLayout** layout) {
  const std::string id = std::string("lenia.") + name;
  auto* row = new QWidget(this);
  row->setObjectName(QString::fromStdString(id + ".row"));
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(5);
  auto* combo = new QComboBox(row);
  combo->setAccessibleName(QStringLiteral("Lenia ") + caption);
  combo->setPlaceholderText(QString(QChar(0x2014)));
  for (const auto label : labels) combo->addItem(text(label));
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
    core::LeniaPatch patch;
    patch.*edit = value;
    apply_discrete(patch);
  };
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [submit](int index) {
    if (index >= 0) submit(static_cast<T>(index));
  });
  bind_property_default(combo, core::LeniaSettings{}.*member, submit);
  auto* label = new QLabel(caption, row);
  label->setBuddy(combo);
  row_layout->addWidget(label);
  row_layout->addWidget(combo, 1);
  layout_->addWidget(row);
  if (layout) *layout = row_layout;
  return row;
}

QWidget* LeniaEffectControls::add_check(QHBoxLayout* row, const char* caption, const char* name,
    bool core::LeniaSettings::* member, std::optional<bool> core::LeniaPatch::* edit) {
  const std::string id = std::string("lenia.") + name;
  auto* check = new MixedStateCheckBox(caption, row->parentWidget(), false);
  check->setAccessibleName(QStringLiteral("Lenia ") + caption);
  check->setToolTip(tooltip(id));
  bind(check, id);
  updates_.push_back([check, member](const Entries& entries) {
    const bool first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(check);
    check->setCheckState(mixed ? Qt::PartiallyChecked : first ? Qt::Checked : Qt::Unchecked);
  });
  const auto set = [this, edit](bool value) {
    core::LeniaPatch patch;
    patch.*edit = value;
    apply_discrete(patch);
  };
  connect(check, &QCheckBox::checkStateChanged, this, [this, set](Qt::CheckState state) {
    if (!refreshing_ && state != Qt::PartiallyChecked) set(state == Qt::Checked);
  });
  bind_property_default(check, core::LeniaSettings{}.*member, set);
  row->addWidget(check);
  return check;
}

// Color Map: replaces the FX color ramp below with one of the Vecto maps in one undo step.
QWidget* LeniaEffectControls::add_color_map_row() {
  auto* row = new QWidget(this);
  row->setObjectName("lenia.color_map.row");
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(5);
  auto* combo = new QComboBox(row);
  combo->setObjectName("lenia.color_map");
  combo->setAccessibleName(QStringLiteral("Lenia Color Map"));
  combo->setPlaceholderText(QStringLiteral("Custom"));
  bind_attribute_help(combo, QStringLiteral("effect.item.lenia.color_map"), {}, QStringLiteral("Color Map"));
  combo->setToolTip(tooltip("lenia.color_map"));
  for (const auto& map : core::lenia_color_maps()) combo->addItem(text(map.label), text(map.name));
  updates_.push_back([combo](const Entries& entries) {
    const auto* map = matching_color_map(entries);
    const QSignalBlocker blocker(combo);
    combo->setCurrentIndex(map ? combo->findData(text(map->name)) : -1);
  });
  connect(combo, qOverload<int>(&QComboBox::activated), this, [this, combo](int index) {
    if (index < 0 || refreshing_) return;
    if (const auto* map = core::find_lenia_color_map(combo->itemData(index).toString().toStdString())) {
      apply_color_map(*map);
    }
  });
  auto* label = new QLabel(QStringLiteral("Color Map"), row);
  label->setBuddy(combo);
  row_layout->addWidget(label);
  row_layout->addWidget(combo, 1);
  layout_->addWidget(row);
  return row;
}

void LeniaEffectControls::apply_color_map(const core::LeniaColorMap& map) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!begin_gesture("Lenia Color Map")) return;
  core::EffectProperties properties;
  properties.texture_stops = core::lenia_color_map_stops(map);
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}

// Pause, Restart, Freeze and Unfreeze: session controls of the running simulation,
// plus the undoable Freeze capture into the document.
QWidget* LeniaEffectControls::add_live_row() {
  auto* row = new QWidget(this);
  row->setObjectName("lenia.live.row");
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(5);
  const auto button = [&](const char* label, const char* name, const char* help) {
    auto* result = new QPushButton(label, row);
    result->setObjectName(name);
    result->setAccessibleName(QStringLiteral("Lenia ") + label);
    bind_attribute_help(result, QString::fromLatin1(help), {}, label);
    result->setToolTip(attribute_tooltip(QString::fromLatin1(help)));
    row_layout->addWidget(result, 1);
    return result;
  };
  pause_ = button("Pause", "lenia.pause", "effect.item.lenia.pause");
  auto* restart = button("Restart", "lenia.restart", "effect.item.lenia.restart");
  auto* freeze_button = button("Freeze", "lenia.freeze", "effect.item.lenia.freeze");
  auto* unfreeze = button("Unfreeze", "lenia.unfreeze", "effect.item.lenia.unfreeze");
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
    core::LeniaPatch patch;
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
        : QStringLiteral("Not frozen: renders and exports grow the creatures anew. Freeze keeps this result."));
  });
  layout_->addWidget(row);
  return row;
}

// The canvas reads each running simulation back once; one undo step stores them all.
void LeniaEffectControls::freeze() {
  if (refreshing_) return;
  const auto entries = targets();
  if (entries.empty()) return;
  std::vector<std::pair<core::EffectSelection, std::shared_future<renderer::ReactionDiffusionCapture>>> pending;
  for (const auto& t : entries) {
    pending.emplace_back(t.selection, renderer::capture_reaction_diffusion(t.selection.effect));
  }
  previewed_();
  // The captures complete on the next canvas draw.
  QElapsedTimer waited;
  waited.start();
  const auto ready = [&] {
    return std::ranges::all_of(pending, [](const auto& item) {
      return item.second.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    });
  };
  while (!ready() && waited.elapsed() < 3000) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
  if (!ready()) {
    failed_(QStringLiteral("The Live Lenia is not running on the canvas"));
    return;
  }
  if (gesture_) gesture_.commit();
  if (!begin_gesture("Freeze Lenia")) return;
  bool captured{};
  for (const auto& [selection, future] : pending) {
    const auto capture = future.get();
    if (!capture) continue;
    core::LeniaPatch patch;
    patch.frozen = capture;
    core::EffectProperties properties;
    properties.lenia = patch;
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

bool LeniaEffectControls::gestureActive() const {
  return static_cast<bool>(gesture_);
}

void LeniaEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::lenia;
  setVisible(active_);
  if (active_) refresh();
}

auto LeniaEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::lenia)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::lenia) {
      result.push_back({t, found->lenia, found->noise_texture.stops});
    }
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> LeniaEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets()) {
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  }
  return result;
}

void LeniaEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field,
      {.animatable = true, .addresses = [this, property] { return addresses(property); }, .property = property},
      [this] {
        refresh();
        changed_();
      },
      failed_, this);
}

bool LeniaEffectControls::begin_gesture(const char* label) {
  return gesture_.begin_effects(label, [this]() -> const Entries& { return gesture_start_ = targets(); });
}

void LeniaEffectControls::preview(const core::LeniaPatch& patch) {
  core::EffectProperties properties;
  properties.lenia = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
}

void LeniaEffectControls::apply_discrete(const core::LeniaPatch& patch) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!begin_gesture("Edit Lenia")) return;
  core::EffectProperties properties;
  properties.lenia = patch;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}

void LeniaEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void LeniaEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  for (const auto& [row, applies] : visibility_) {
    row->setVisible(std::ranges::all_of(entries, [&](const auto& t) { return applies(t.settings); }));
  }
  bindings_.refresh();
}

void LeniaEffectControls::refresh() {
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
