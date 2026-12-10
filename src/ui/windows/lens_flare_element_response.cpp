#include "lens_flare_element_controls.hpp"
#include "attribute_help.hpp"
#include "mixed_value_widgets.hpp"
#include "spline_profile_editor.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/profile_animation.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <algorithm>

// The selected element's Use Lens Aperture (LF-2a) and Face Light (LF-2c) switches and
// its response curves, part of LensFlareElementControls.
namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }

std::optional<std::size_t> index_of(const std::vector<core::LensFlareElement>& elements, const core::Uuid& id) {
  const auto found = std::ranges::find(elements, id, &core::LensFlareElement::id);
  if (found == elements.end()) return std::nullopt;
  return std::size_t(found - elements.begin());
}

bool same_shape(const std::vector<core::SplineProfilePoint>& a, const std::vector<core::SplineProfilePoint>& b) {
  return std::ranges::equal(a, b, [](const auto& p, const auto& q) {
    return p.position == q.position && p.value == q.value && p.in_handle == q.in_handle && p.out_handle == q.out_handle;
  });
}
} // namespace

QWidget* LensFlareElementControls::aperture_toggle() {
  auto* field = new MixedStateCheckBox(QStringLiteral("Use Lens Aperture"), this, false);
  field->setObjectName(QStringLiteral("lens_flare.element.use_aperture"));
  field->setAccessibleName(QStringLiteral("Lens Flare Element Use Lens Aperture"));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this] { return addresses("use_aperture"); },
      .property = "lens_flare.element.use_aperture"}, host_.changed, host_.failed, this);
  updates_.push_back([this, field](const std::vector<LensFlareTarget>& entries) {
    const auto* first = selected(entries.front());
    if (!first) return;
    const auto index = *index_of(entries.front().settings.elements, first->id);
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.elements[index].use_aperture != first->use_aperture;
    });
    const QSignalBlocker blocker(field);
    field->setCheckState(mixed ? Qt::PartiallyChecked : first->use_aperture ? Qt::Checked : Qt::Unchecked);
  });
  connect(field, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState value) {
    if (refreshing_ || value == Qt::PartiallyChecked) return;
    host_.apply(element_patch([&](auto& patch) { patch.use_aperture = value == Qt::Checked; }));
  });
  return field;
}

QWidget* LensFlareElementControls::face_light_toggle() {
  auto* field = new MixedStateCheckBox(QStringLiteral("Face Light"), this, false);
  field->setObjectName(QStringLiteral("lens_flare.element.face_light"));
  field->setAccessibleName(QStringLiteral("Lens Flare Element Face Light"));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this] { return addresses("face_light"); },
      .property = "lens_flare.element.face_light"}, host_.changed, host_.failed, this);
  updates_.push_back([this, field](const std::vector<LensFlareTarget>& entries) {
    const auto* first = selected(entries.front());
    if (!first) return;
    const auto index = *index_of(entries.front().settings.elements, first->id);
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) {
      return t.settings.elements[index].face_light != first->face_light;
    });
    const QSignalBlocker blocker(field);
    field->setCheckState(mixed ? Qt::PartiallyChecked : first->face_light ? Qt::Checked : Qt::Unchecked);
  });
  connect(field, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState value) {
    if (refreshing_ || value == Qt::PartiallyChecked) return;
    host_.apply(element_patch([&](auto& patch) { patch.face_light = value == Qt::Checked; }));
  });
  return field;
}

std::vector<core::AnimationPropertyAddress> LensFlareElementControls::curve_point_addresses(
    const std::vector<core::Uuid>& selected_points) const {
  std::vector<core::AnimationPropertyAddress> result;
  const auto entries = host_.targets();
  if (entries.empty() || !compatible(entries) || !selected_) return result;
  const auto element_index = index_of(entries.front().settings.elements, *selected_);
  if (!element_index) return result;
  const auto& curve = core::lens_flare_curves()[response_curve_];
  const auto& primary = entries.front().settings.elements[*element_index].*curve.member;
  for (const auto& id : selected_points) {
    const auto found = std::ranges::find(primary, id, &core::SplineProfilePoint::id);
    if (found == primary.end()) continue;
    const auto index = std::size_t(found - primary.begin());
    for (const auto& t : entries) {
      const auto& element = t.settings.elements[*element_index];
      const auto& points = element.*curve.member;
      const auto mapped = core::corresponding_profile_index(index, primary.size(), points.size());
      if (!mapped) return {};
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) \
      if (core::profile_animation_field_used(ID, *mapped, points.size())) \
        result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, \
            core::lens_flare_curve_point_field(element.id, curve.field, points[*mapped].id, ID))});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }
  return result;
}

QWidget* LensFlareElementControls::response() {
  auto* box = new QWidget(this);
  auto* layout = new QVBoxLayout(box);
  layout->setContentsMargins(0, 2, 0, 0);
  layout->setSpacing(4);

  // Which curve the editor shows: transient UI, kept while the element changes.
  auto* choice = new QComboBox(box);
  for (const auto& curve : core::lens_flare_curves()) choice->addItem(text(curve.label));
  choice->setCurrentIndex(int(response_curve_));
  choice->setObjectName(QStringLiteral("lens_flare.element.response_curve"));
  choice->setAccessibleName(QStringLiteral("Lens Flare Element Response Curve"));
  bind_attribute_help(choice, QStringLiteral("effect.item.lens_flare.element.item.response_curve"));
  auto* row = new QWidget(box);
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(5);
  auto* caption = new QLabel(QStringLiteral("Response"), row);
  caption->setBuddy(choice);
  row_layout->addWidget(caption);
  row_layout->addWidget(choice, 1);
  layout->addWidget(row);

  const auto apply_curve = [this](const std::vector<core::SplineProfilePoint>& points, bool whole) {
    const auto entries = host_.targets();
    if (entries.empty() || !selected_) return core::ActionResult{false, "No selected Lens Flare element"};
    std::vector<core::EffectSelection> selection;
    for (const auto& t : entries) selection.push_back(t.selection);
    const auto& curve = core::lens_flare_curves()[response_curve_];
    const auto properties = element_patch([&](core::LensFlareElementPatch& patch) { patch.*curve.patch = points; });
    return editor_.effects.set_effect_properties(selection, properties,
        whole ? "Reset Lens Flare Response" : "Edit Lens Flare Response");
  };
  auto* curve = new SplineProfileEditor(editor_, SplineProfileEditor::Owner::effect, {}, "Response", {}, 0, 1, {},
      [this](std::vector<core::Uuid>) { bindings_.refresh(); }, [this] { host_.changed(); },
      [this] {
        bindings_.refresh();
        host_.previewed();
      },
      host_.failed, box, [apply_curve](const auto& points, bool) { return apply_curve(points, false); });
  curve->setObjectName(QStringLiteral("lens_flare.element.response"));
  curve->setDefaultValue(flat_curve_);
  curve->setWholeProfileApplyCallback([apply_curve](const auto& points, bool) { return apply_curve(points, true); });
  curve->setGestureCallbacks({host_.begin, host_.commit, host_.cancel});
  bind_attribute_help(curve, QStringLiteral("effect.item.lens_flare.element.item.response"));
  bindings_.leading(editor_, curve, {.animatable = true, .label = "Response",
      .addresses = [this, curve] { return curve_point_addresses(curve->selected_point_ids()); }, .compound = true},
      host_.changed, host_.failed, curve);
  layout->addWidget(curve);

  const auto update = [this, curve](const std::vector<LensFlareTarget>& entries) {
    const auto* first = selected(entries.front());
    if (!first) return;
    const auto& spec = core::lens_flare_curves()[response_curve_];
    curve->setRangePresentation(false, 0, text(spec.input), QStringLiteral("Brightness"));
    const auto index = *index_of(entries.front().settings.elements, first->id);
    const auto shown = [&](const core::LensFlareElement& element) -> const std::vector<core::SplineProfilePoint>& {
      const auto& points = element.*spec.member;
      return points.empty() ? flat_curve_ : points;
    };
    const auto& points = shown(*first);
    curve->setProfile(points);
    auto count = points.size();
    bool endpoints_only{}, mixed{};
    for (const auto& t : entries) {
      const auto& next = shown(t.settings.elements[index]);
      count = std::min(count, next.size());
      endpoints_only |= next.size() != points.size();
      mixed |= !same_shape(points, next);
    }
    curve->setCorrespondingPointCount(count, endpoints_only);
    curve->setProperty("vectoMixed", mixed);
  };
  updates_.push_back(update);
  connect(choice, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, update](int value) {
    if (value < 0) return;
    response_curve_ = std::size_t(value);
    const auto entries = host_.targets();
    if (!entries.empty()) update(entries);
    bindings_.refresh();
  });
  return box;
}
} // namespace vecto::ui::windows
