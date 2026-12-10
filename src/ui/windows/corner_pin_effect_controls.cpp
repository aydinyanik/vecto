#include "corner_pin_effect_controls.hpp"
#include "coordinate_mode_row.hpp"
#include "perspective_stabilize_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "attribute_tooltips.hpp"
#include "collapsible_attribute_section.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/surface_pin.hpp"
#include "vecto/core/tracking_commands.hpp"
#include <QtCore/QScopedValueRollback>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>

namespace vecto::ui::windows {
namespace {
struct Number {
  double core::CornerPinSettings::*value;
  std::optional<double> core::CornerPinPatch::*patch;
  double initial, minimum, maximum;
};
// The eight coordinates and Strength, then the lens (index 9..18: K1..K3, P1, P2, focal, centre, aspect, skew).
constexpr std::array<Number, 19> numbers{{
#define CORNER_NUMBER(NAME, DEFAULT, LOW, HIGH) {&core::CornerPinSettings::NAME, &core::CornerPinPatch::NAME, DEFAULT, LOW, HIGH},
  VECTO_CORNER_PIN_PROPERTIES(CORNER_NUMBER)
  VECTO_CORNER_PIN_LENS_PROPERTIES(CORNER_NUMBER)
#undef CORNER_NUMBER
}};
constexpr std::array labels{"Top Left X", "Top Left Y", "Top Right X", "Top Right Y",
    "Bottom Right X", "Bottom Right Y", "Bottom Left X", "Bottom Left Y", "Strength",
    "Lens K1", "Lens K2", "Lens K3", "Lens P1", "Lens P2", "Lens Focal", "Lens Center X", "Lens Center Y", "Lens Aspect", "Lens Skew"};
constexpr std::size_t kLensFirst = 9;
std::string_view property_name(std::size_t index) {
  return index < kLensFirst ? core::corner_pin_property_names[index] : core::corner_pin_lens_property_names[index - kLensFirst];
}
// The incoming rectangle a Corner Pin has on this frame. A style shared by owners whose rectangles
// differ has no single one (`ambiguous`); a hidden, inactive or disabled pin has none.
std::optional<core::Rect> incoming_rectangle(const core::EvaluatedScene& scene, const core::Uuid& effect, bool& ambiguous) {
  std::optional<core::Rect> found;
  ambiguous = false;
  const auto visit = [&](const auto& styles) {
    for (const auto& style : styles)
      for (const auto& fx : style.effects)
        if (fx.effect == effect && fx.type == core::EffectType::corner_pin && !fx.corner_pin_source_bounds.empty()) {
          if (found && !(*found == fx.corner_pin_source_bounds)) ambiguous = true;
          found = fx.corner_pin_source_bounds;
        }
  };
  for (const auto& item : scene.items) visit(item.style_program);
  for (const auto& scope : scene.paint_scopes) visit(scope.filters);
  return ambiguous ? std::nullopt : found;
}
// A group's Corner Pin filters its paint scope, whose coordinates are the artboard's.
bool paint_scope_pin(const core::EvaluatedScene& scene, const core::Uuid& effect) {
  return std::ranges::any_of(scene.paint_scopes, [&](const auto& scope) {
    return std::ranges::any_of(scope.filters, [&](const auto& style) {
      return std::ranges::any_of(style.effects, [&](const auto& fx) { return fx.effect == effect; });
    });
  });
}
// Whether the mode or any coordinate of the pin is keyed or written by a node graph this frame.
bool animated_coordinates(core::EditorServices& editor, const core::EffectSelection& target) {
  const auto prefix = core::effect_animation_property(target.effect, "corner_pin.");
  const auto strength = core::effect_animation_property(target.effect, "corner_pin.strength");
  const auto coordinate = [&](std::string_view property) { return property.starts_with(prefix) && property != strength; };
  return std::ranges::any_of(editor.session.document().composed_read_animation_tracks(), [&](const core::AnimationTrack& track) {
           return track.owner == target.definition && coordinate(track.property);
         }) ||
         std::ranges::any_of(editor.node_graphs.graph_evaluation().writes, [&](const core::AnimationSample& write) {
           return write.owner == target.definition && coordinate(write.property);
         });
}
}
CornerPinEffectControls::CornerPinEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("CornerPinEffectControls"); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  auto* root = new QVBoxLayout(this); root->setContentsMargins(0,0,0,0); root->setSpacing(5); root->setAlignment(Qt::AlignTop);
  root->addWidget(number(8));
  root->addWidget(mode_row());
  auto* grid = new QGridLayout; grid->setContentsMargins(0,0,0,0); grid->setSpacing(5); root->addLayout(grid);
  for (std::size_t i = 0; i < 8; ++i) grid->addWidget(number(i), int(i/2), int(i%2));
  // Lens (calibrated footage): Pin to Surface writes it from the tracker's known lens.
  const auto lens = add_attribute_group(root, QStringLiteral("Lens"), this);
  lens.section->setObjectName(QStringLiteral("corner_pin.lens")); lens.section->setDefaultExpanded(false);
  auto* lens_grid = new QGridLayout; lens_grid->setContentsMargins(0,0,0,0); lens_grid->setSpacing(5); lens.column->addLayout(lens_grid);
  // The shared lens model (TRACK-004): Lens Model first, K1..K3, P1, P2 as on a camera, then its frame.
  lens.column->insertWidget(0, lens_model_row());
  lens_grid->addWidget(number(9), 0, 0); lens_grid->addWidget(number(10), 0, 1);
  lens_grid->addWidget(number(11), 1, 0); lens_grid->addWidget(number(12), 1, 1);
  lens_grid->addWidget(number(13), 2, 0);
  lens_grid->addWidget(number(14), 3, 0, 1, 2);
  lens_grid->addWidget(number(15), 4, 0); lens_grid->addWidget(number(16), 4, 1);
  lens_grid->addWidget(number(17), 5, 0); lens_grid->addWidget(number(18), 5, 1);
  // Perspective stabilization (spec 7): shown for the footage's pin a Perspective Stabilize graph drives.
  const auto stabilize = add_attribute_group(root, QStringLiteral("Perspective Stabilize"), this);
  stabilize.section->setObjectName(QStringLiteral("corner_pin.stabilize"));
  auto* stabilize_controls = new PerspectiveStabilizeControls(editor_, [this] {
    std::vector<core::EffectSelection> pins;
    for (const auto& t : targets()) pins.push_back(t.selection);
    return pins;
  }, [this] { changed_(); }, failed_, this);
  stabilize.column->addWidget(stabilize_controls);
  updates_.push_back([section = stabilize.section, stabilize_controls](const Entries&) { section->setVisible(stabilize_controls->refresh()); });
  hide();
}
CornerPinEffectControls::~CornerPinEffectControls() {
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}
bool CornerPinEffectControls::gestureActive() const { return gesture_ && editor_.session.transaction_active(); }
void CornerPinEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) gesture_.release();
  if (gesture_ && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::corner_pin; setVisible(active_); if (active_) refresh();
}
auto CornerPinEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& target : gesture_ ? gesture_.effects() : selected_(core::EffectType::corner_pin)) {
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!entries) continue;
    const auto it = std::ranges::find(*entries, target.effect, &core::EffectEntry::id);
    if (it != entries->end() && it->type == core::EffectType::corner_pin) result.push_back({target, *it});
  }
  return result;
}
void CornerPinEffectControls::bind(QWidget* field, std::string name) {
  bindings_.leading(editor_, field, {.animatable=true, .addresses=[this, name] {
    std::vector<core::AnimationPropertyAddress> result;
    for (const auto& t : targets()) result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
    return result;
  }}, [this] { refresh(); changed_(); }, failed_, this);
}
QWidget* CornerPinEffectControls::number(std::size_t index) {
  const auto& p = numbers[index]; const double scale = index == 8 ? 100. : 1.;
  const auto name = std::string(property_name(index));
  // K1..K3 and P1/P2 are small dimensionless coefficients (fine steps, the camera's decimals); focal
  // and centre are owner-local units.
  const bool coefficient = index >= kLensFirst && index < kLensFirst + 3, tangential = index >= kLensFirst + 3 && index < kLensFirst + 5;
  auto* wrapper = ui::make_numeric_field(labels[index], p.initial*scale,
      {.object_name=QString::fromStdString(name), .accessible_name=QString("Corner Pin ")+labels[index],
       .minimum=p.minimum*scale, .maximum=p.maximum*scale, .decimals=tangential ? 5 : coefficient ? 4 : 2,
       .step=tangential ? .0001 : coefficient ? .001 : 1}, this);
  auto* field = wrapper->editor(); if (index == 8) field->setSuffix("%");
  bind(field, name);
  updates_.push_back([field, index, scale](const Entries& entries) {
    const auto member = numbers[index].value; const double value = entries.front().entry.corner_pin.*member;
    set_numeric_mixed(*field, std::ranges::any_of(entries, [member, value](const auto& t) {
      return t.entry.corner_pin.*member != value;
    }), value*scale);
  });
  // A coordinate rests at zero (Offsets) or on its incoming corner (Destinations), per target.
  if (index < 8) field->setResetCallback([this, index] { reset_coordinate(index); });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, index, scale](double value) { edit(index, value/scale); });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); }); return wrapper;
}
QWidget* CornerPinEffectControls::mode_row() {
  const auto name = std::string(core::kCornerPinCoordinateMode);
  auto* field = coordinate_mode_combo(this, name, CoordinateModeOwner::corner_pin);
  bind(field, name);
  updates_.push_back([this, field](const Entries& entries) {
    const QSignalBlocker blocker(field);
    // A group's pin works in its paint scope, i.e. artboard coordinates.
    const bool artboard = std::ranges::all_of(entries, [this](const auto& t) {
      return paint_scope_pin(editor_.frame.scene(), t.selection.effect);
    });
    field->setItemText(1, coordinate_destinations_label(artboard));
    const auto mode = entries.front().entry.corner_pin.coordinate_mode;
    const bool mixed = std::ranges::any_of(entries, [mode](const auto& t) { return t.entry.corner_pin.coordinate_mode != mode; });
    set_combo_mixed(*field, mixed, int(mode), QStringLiteral("Mixed coordinate modes"));
  });
  connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) { switch_mode(value); });
  bind_property_default(field, 0, [this](int value) { switch_mode(value); });
  auto* row = new QWidget(this); auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  auto* label = new QLabel(QStringLiteral("Coordinates"), row); label->setBuddy(field);
  layout->addWidget(label); layout->addWidget(field, 1);
  // A pin driven by a surface (Pin to Surface) can take the surface's own corners, and holds the
  // last valid corners on lost frames (Hold, on by default).
  auto* snap = new QToolButton(row);
  snap->setObjectName(QStringLiteral("corner_pin.snap_surface"));
  snap->setText(QStringLiteral("Snap to Surface"));
  snap->setToolTip(attribute_tooltip(QStringLiteral("effect.item.corner_pin.snap_surface")));
  snap->hide();
  layout->addWidget(snap);
  auto* hold = new MixedStateCheckBox(QStringLiteral("Hold"), row, true);
  hold->setObjectName(QStringLiteral("corner_pin.surface_hold"));
  hold->setAccessibleName(QStringLiteral("Surface Pin Hold"));
  hold->setToolTip(attribute_tooltip(QStringLiteral("effect.item.corner_pin.surface_hold")));
  hold->hide();
  bindings_.leading(editor_, hold, {.animatable=true, .addresses=[this] { return hold_addresses(); }},
                    [this] { refresh(); changed_(); }, failed_, this);
  layout->addWidget(hold);
  updates_.push_back([this, snap, hold](const Entries& entries) {
    const auto owners = pinned_owners();
    snap->setVisible(!owners.empty()); hold->setVisible(!owners.empty());
    // The sampled (keyed) Hold of every pin at the current frame.
    std::optional<bool> shown; bool mixed{};
    const auto& displayed = editor_.session.displayed_document();
    for (const auto& owner : owners)
      for (const auto& [ref, pin] : core::surface_pins(displayed, owner)) {
        if (std::ranges::none_of(entries, [&](const auto& t) { return t.selection.effect == pin.effect; })) continue;
        const auto* tag = core::node_graph(displayed, ref);
        if (const auto* sample = tag ? core::graph_node(*tag, pin.sample) : nullptr) {
          if (shown && *shown != sample->boolean_values[0]) mixed = true;
          shown = sample->boolean_values[0];
        }
      }
    const QSignalBlocker blocker(hold);
    hold->setCheckState(mixed ? Qt::PartiallyChecked : shown.value_or(true) ? Qt::Checked : Qt::Unchecked);
  });
  connect(snap, &QToolButton::clicked, this, [this] { finish(editor_.tracking.snap_to_surface(pinned_owners())); });
  connect(hold, &QCheckBox::clicked, this, [this](bool value) {
    if (refreshing_) return;
    auto result = editor_.session.begin_transaction("Edit Surface Pin Hold");
    if (result.ok) result = editor_.node_graphs.edit_graph_values(hold_addresses(), value);
    if (!result.ok) { if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction(); finish(result); return; }
    finish(editor_.session.commit_transaction());
  });
  return row;
}
std::vector<core::Uuid> CornerPinEffectControls::pinned_owners() const {
  std::vector<core::Uuid> owners;
  const auto& document = editor_.session.document();
  for (const auto& t : targets())
    for (const auto& owner : document.appearance.style_owners(t.selection.definition))
      for (const auto& [ref, pin] : core::surface_pins(document, owner))
        if (pin.effect == t.selection.effect && std::ranges::find(owners, owner) == owners.end()) owners.push_back(owner);
  return owners;
}
std::vector<core::AnimationPropertyAddress> CornerPinEffectControls::hold_addresses() const {
  std::vector<core::AnimationPropertyAddress> addresses;
  const auto& document = editor_.session.document();
  const auto entries = targets();
  for (const auto& owner : pinned_owners())
    for (const auto& [ref, pin] : core::surface_pins(document, owner))
      if (std::ranges::any_of(entries, [&](const auto& t) { return t.selection.effect == pin.effect; }))
        addresses.push_back(core::surface_pin_hold_address(owner, ref.tag, pin));
  return addresses;
}
QWidget* CornerPinEffectControls::lens_model_row() {
  // The lens equation (Step), like the camera's Lens Model (TRACK-004): keyed, Auto Key and reset
  // through the shared binding; Pin to Surface writes it from the tracker's lens.
  const auto name = std::string(core::kCornerPinLensModel);
  auto* field = new QComboBox(this);
  for (std::size_t i = 0; i < core::kLensModelIds.size(); ++i)
    field->addItem(QString::fromUtf8(core::kLensModelLabels[i].data(), qsizetype(core::kLensModelLabels[i].size())));
  field->setObjectName(QString::fromStdString(name)); field->setAccessibleName(QStringLiteral("Corner Pin Lens Model"));
  field->setToolTip(attribute_tooltip(QStringLiteral("effect.item.corner_pin.lens_model")));
  bind(field, name);
  updates_.push_back([field](const Entries& entries) {
    const QSignalBlocker blocker(field);
    const auto model = entries.front().entry.corner_pin.lens_model;
    const bool mixed = std::ranges::any_of(entries, [model](const auto& t) { return t.entry.corner_pin.lens_model != model; });
    set_combo_mixed(*field, mixed, int(model), QStringLiteral("Mixed lens models"));
  });
  connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int value) { set_lens_model(value); });
  bind_property_default(field, 0, [this](int value) { set_lens_model(value); });
  auto* row = new QWidget(this); auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(5);
  auto* label = new QLabel(QStringLiteral("Lens Model"), row); label->setBuddy(field);
  layout->addWidget(label); layout->addWidget(field, 1);
  return row;
}
void CornerPinEffectControls::set_lens_model(int value) {
  if (refreshing_ || value < 0 || std::size_t(value) >= core::kLensModelIds.size()) return;
  if (gesture_.stale()) gesture_.release();
  if (gesture_) gesture_.commit();
  core::EffectProperties patch; patch.corner_pin.emplace().lens_model = static_cast<core::LensModelKind>(value);
  if (gesture_.begin_effects("Edit Corner Pin Lens Model", [this] { return targets(); }) && gesture_.submit_effects(patch)) gesture_.commit();
}
void CornerPinEffectControls::switch_mode(int value) {
  if (refreshing_ || value < 0) return;
  if (gesture_.stale()) gesture_.release();
  if (gesture_) gesture_.commit();
  const auto mode = static_cast<core::CornerPinCoordinateMode>(value);
  if (!gesture_.begin_effects("Edit Corner Pin Coordinate Mode", [this] { return targets(); })) return;
  // Static coordinates are converted so the artwork stays in place (8.3); keyed or graph-driven
  // ones keep their values (converting curves or graph inputs is not this edit's to do).
  std::size_t kept{};
  for (const auto& t : targets()) {
    core::EffectProperties patch; auto& pin = patch.corner_pin.emplace(); pin.coordinate_mode = mode;
    bool ambiguous{};
    const auto source = incoming_rectangle(editor_.frame.scene(), t.selection.effect, ambiguous);
    if (t.entry.corner_pin.coordinate_mode != mode) {
      if (source && !animated_coordinates(editor_, t.selection)) {
        const auto values = core::corner_pin_coordinates_for(mode, *source, core::corner_pin_quad(t.entry.corner_pin, *source));
        for (std::size_t i = 0; i < 8; ++i) pin.*numbers[i].patch = values[i];
      } else ++kept;
    }
    if (!gesture_.check(editor_.effects.set_effect_properties({t.selection}, patch))) return;
  }
  gesture_.commit();
  if (kept) failed_(QStringLiteral("Coordinates kept their values on %1 Corner Pin(s): they are keyed, graph-driven or have no "
                                   "incoming rectangle on this frame, so the artwork may jump").arg(kept));
}
void CornerPinEffectControls::reset_coordinate(std::size_t index) {
  if (refreshing_ || index >= 8) return;
  if (gesture_.stale()) gesture_.release();
  if (gesture_) gesture_.commit();
  const auto entries = targets(); if (entries.empty()) return;
  // Destinations rest on this frame's incoming corner, resolved per pin (one rectangle per style).
  std::vector<std::pair<core::EffectSelection, core::Point>> rests;
  for (const auto& t : entries) {
    const auto mode = t.entry.corner_pin.coordinate_mode;  // the displayed (sampled) mode decides
    bool ambiguous{};
    const auto source = mode == core::CornerPinCoordinateMode::destinations
        ? incoming_rectangle(editor_.frame.scene(), t.selection.effect, ambiguous) : std::optional{core::Rect{}};
    if (!source) {
      failed_(ambiguous ? QStringLiteral("The Corner Pin's style is shared by objects of different sizes: reset it on one object's own style")
                        : QStringLiteral("The Corner Pin has no incoming rectangle on this frame (hidden, outside its time or disabled): "
                                         "Reset needs one in Destinations mode"));
      return;
    }
    rests.push_back({t.selection, core::corner_pin_rest(mode, *source, index / 2)});
  }
  if (!editor_.session.begin_transaction("Reset Corner Pin").ok) return;
  bool ok = true;
  for (const auto& [selection, rest] : rests) {
    core::EffectProperties patch; patch.corner_pin.emplace().*numbers[index].patch = index % 2 ? rest.y : rest.x;
    if (!editor_.effects.set_effect_properties({selection}, patch).ok) { ok = false; break; }
  }
  const auto result = ok ? editor_.session.commit_transaction() : editor_.session.cancel_transaction();
  finish(ok ? result : core::ActionResult{false, "Cannot reset the Corner Pin coordinate"});
}
void CornerPinEffectControls::edit(std::size_t index, double value) {
  if (refreshing_) return;
  if (gesture_.stale()) gesture_.release();
  core::EffectProperties patch; patch.corner_pin.emplace().*numbers[index].patch = value;
  if (gesture_.begin_effects("Edit Corner Pin", [this] { return targets(); }) && gesture_.submit_effects(patch)) previewed_();
}
void CornerPinEffectControls::finish(const core::ActionResult& result) {
  refresh(); if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
}
void CornerPinEffectControls::refresh_values() {
  if (gesture_.stale()) gesture_.release();
  if (gesture_) return;
  const auto entries = targets(); if (entries.empty()) return;
  const QScopedValueRollback guard(refreshing_, true);
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}
void CornerPinEffectControls::refresh() {
  if (gesture_.stale()) gesture_.release();
  if (!active_ || gesture_) return;
  const QScopedValueRollback guard(refreshing_, true); std::vector<std::string> structure;
  for (const auto& t : targets()) { structure.push_back(t.selection.definition.text()); structure.push_back(t.selection.effect.text()); }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
}
} // namespace vecto::ui::windows
