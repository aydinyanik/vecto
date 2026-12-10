#include "solid_controls.hpp"

#include "attribute_group_header.hpp"
#include "collapsible_attribute_section.hpp"
#include "ray_visibility_section.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/solid_commands.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/parametric_3d.hpp"
#include "../numeric_field.hpp"

#include <QtWidgets/QFormLayout>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace vecto::ui::windows {
namespace {

// A new shadow catcher's value, for Reset to Default.
std::optional<core::PropertyValue> plane_default(std::string_view id) {
  const core::PlaneIntent plane;
  if (id == core::kPlaneShadowsOnTransparent) return plane.shadows_on_transparent;
  if (id == core::kPlaneBaseColor) return plane.material.base_color;
  for (std::size_t index = 0; index < core::kPlaneNumbers.size(); ++index)
    if (core::kPlaneNumbers[index].id == id) return *core::plane_number_member(plane, index);
  return std::nullopt;
}

// A new area light's value, for Reset to Default.
std::optional<core::PropertyValue> light_default(std::string_view id) {
  const core::AreaLightIntent light;
  if (id == core::kAreaLightColor) return light.color;
  if (id == core::kAreaLightScrim) return light.scrim;
  for (std::size_t index = 0; index < core::kAreaLightNumbers.size(); ++index)
    if (core::kAreaLightNumbers[index].id == id) return *core::area_light_number_member(light, index);
  return std::nullopt;
}

// A new solid tag's value, for Reset to Default.
std::optional<core::PropertyValue> solid_default(std::string_view id) {
  if (id == core::kParametric3DEdges) return std::string("fillet");
  if (id.starts_with(core::kParametric3DPrefix)) {
    for (const auto& choice : core::parametric_3d_choices())
      if (choice.id == id) return std::string(choice.options.front().value);
    const core::Parametric3DIntent defaults;
    for (const auto& spec : core::parametric_3d_numbers())
      if (spec.id == id) return defaults.*spec.member;
  }
  if (core::plane_property(id)) return plane_default(id);
  if (core::area_light_property(id)) return light_default(id);
  const core::SolidIntent solid;
  if (id == core::kSolidMode) return std::string(core::solid_mode_name(solid.mode));
  if (id == core::kSolidDirection) return std::string(core::solid_direction_name(solid.direction));
  if (id == core::kSolidSmoothing) return std::string(core::solid_smoothing_name(solid.smoothing));
  if (id == core::kSolidAngleLimit) return solid.angle_limit;
  if (id == core::kSolidReceiveShadows) return solid.receive_shadows;
  for (const auto& flag : core::kRayVisibilityFlags)
    if (flag.solid_id == id) return solid.visibility.*flag.member;
  if (id == core::kSolidBaseColor) return solid.material.base_color;
  for (std::size_t index = 0; index < core::kSolidNumbers.size(); ++index)
    if (core::kSolidNumbers[index].id == id) return *core::solid_number_member(solid, index);
  return std::nullopt;
}

// Related numbers share a row when the registry lists them next to each other.
bool paired(std::string_view first, std::string_view second) {
  static constexpr std::array<std::array<std::string_view, 2>, 12> pairs{{
      {core::kSolidDepth, core::kSolidBevelRadius}, {core::kSolidRoughness, core::kSolidMetalness},
      {core::kSolidCoat, core::kSolidTransmission}, {core::kSolidSubsurfaceWeight, core::kSolidSubsurfaceRadius},
      {core::kSolidAoStrength, core::kSolidAoRadius}, {core::kPlaneWidth, core::kPlaneHeight},
      {core::kPlaneRoughness, core::kPlaneMetalness}, {core::kPlaneCoat, core::kPlaneTransmission},
      {core::kPlaneSubsurfaceWeight, core::kPlaneSubsurfaceRadius}, {core::kPlaneAoStrength, core::kPlaneAoRadius},
      {core::kAreaLightWidth, core::kAreaLightHeight}, {core::kAreaLightTiltHorizontal, core::kAreaLightTiltVertical}}};
  return std::ranges::any_of(pairs, [&](const auto& pair) { return pair[0] == first && pair[1] == second; });
}

constexpr std::string_view kSolidMaterialPrefix = "solid.material.";

QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

}  // namespace

SolidControls::SolidControls(core::EditorServices& editor, std::function<void()> changed,
                             std::function<void()> preview, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)),
      failed_(std::move(failed)),
      rows_{editor_, refresh_, edit_,
            {.number_row = QStringLiteral("SolidField_"), .number_field = QStringLiteral("Solid_"),
             .check = QStringLiteral("Solid_"), .choice = QStringLiteral("Solid_"), .label = {},
             .stream = "Edit 3D Attribute", .color = "Edit 3D Color",
             .edit = "Edit 3D Attribute", .reset = "Reset 3D Attribute"},
            [](std::string_view id) { return solid_default(id); },
            [this] { changed_(); },
            [this] { preview_(); },
             [this](QString message) { failed_(std::move(message)); }} {
  setObjectName(QStringLiteral("SolidControls"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(4);
  body_ = new QWidget(this);
  form_ = new QFormLayout(body_);
  form_->setContentsMargins(4, 4, 4, 4);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form_->setAlignment(Qt::AlignTop);
  outer->addWidget(body_);
  remove_ = new QPushButton(QStringLiteral("Remove 3D"), this);
  remove_->setObjectName(QStringLiteral("SolidRemove3D"));
  remove_->setAccessibleName(QStringLiteral("Remove 3D"));
  remove_->setToolTip(QStringLiteral("Remove the 3D solid from the selected objects. Their 2D artwork and 3D placement stay."));
  outer->addWidget(remove_);
  outer->addStretch(1);
  connect(remove_, &QPushButton::clicked, this, [this] { finish(editor_.solids.remove_3d()); });
}

void SolidControls::finish(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

std::string_view SolidControls::section_of(const core::PropertyDescriptor& descriptor) const {
  const auto* definition = core::find_property_definition(descriptor.id);
  return definition ? definition->section : std::string_view{};
}

bool SolidControls::shown(std::string_view id) {
  if (id == "primitive3d.bevel_radius" || id == "primitive3d.bevel_segments") {
    const auto mode = refresh_.layout_value(core::kParametric3DEdges);
    const auto* name = mode ? std::get_if<std::string>(&*mode) : nullptr;
    if (name && *name == "none") return false;
    if (name && *name == "bevel" && id == "primitive3d.bevel_segments") return false;
  }
  if (id == core::kSolidDepth || id == core::kSolidBevelRadius || id == core::kSolidInflateAmount) {
    const auto mode = refresh_.layout_value(core::kSolidMode);
    const auto* name = mode ? std::get_if<std::string>(&*mode) : nullptr;
    if (!name) return true;
    return (*name == core::solid_mode_name(core::SolidMode::inflate)) == (id == core::kSolidInflateAmount);
  }
  if (id == core::kSolidSmoothingAngle) {
    const auto limit = refresh_.layout_value(core::kSolidAngleLimit);
    const auto* enabled = limit ? std::get_if<bool>(&*limit) : nullptr;
    return !enabled || *enabled;
  }
  return true;
}

void SolidControls::refresh() {
  if (edit_ && editor_.session.transaction_active()) return;
  // History or navigation may have completed a transaction outside this page.
  edit_.release();
  static constexpr std::array<std::string_view, 4> prefixes{core::kParametric3DPrefix, core::kSolidPrefix,
                                                           core::kPlanePrefix, core::kAreaLightPrefix};
  auto descriptors = editor_.properties.common_properties({}, prefixes);
  std::ranges::stable_sort(descriptors, {}, [](const auto& value) {
    return !value.id.starts_with(core::kParametric3DPrefix);
  });
  const auto& document = editor_.session.document();
  const auto& selected = editor_.session.inspected_selection().ordered;
  primitive_selected_ = std::ranges::any_of(selected, [&](const auto& id) {
    const auto* primitive = document.find_primitive(id);
    return primitive && primitive->kind == core::PrimitiveKind::parametric_3d;
  });
  if (primitive_selected_) {
    // 3D primitives take Material tags, so their solid material is not presented.
    std::erase_if(descriptors, [](const auto& value) { return value.id.starts_with(kSolidMaterialPrefix); });
  }
  remove_->setVisible(std::ranges::any_of(selected, [&](const auto& id) {
    const auto* primitive = document.find_primitive(id);
    return document.solids.solid(id) && (!primitive || primitive->kind != core::PrimitiveKind::parametric_3d);
  }));
  remove_->setEnabled(editor_.solids.can_remove_3d());
  if (refresh_.update(editor_, std::move(descriptors), {}, true)) {
    InspectorRefresh::refresh_animation(body_);
    return;
  }
  const auto discard = [](QLayoutItem* item) {
    if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
    delete item;
  };
  while (form_->count() > 0) {
    auto* item = form_->takeAt(0);
    // Paired rows are nested layouts; their fields go with them.
    if (auto* nested = item->layout())
      while (nested->count() > 0) discard(nested->takeAt(0));
    discard(item);
  }
  std::string_view section;
  std::vector<const core::PropertyDescriptor*> visible;
  for (const auto& descriptor : refresh_.properties())
    if (shown(descriptor.id)) visible.push_back(&descriptor);
  // Receive Shadows belongs to the Visibility group, beside Casts Shadows.
  const core::PropertyDescriptor* receive_shadows = nullptr;
  if (std::ranges::any_of(visible, [](const auto* value) { return value->id.starts_with(core::kSolidVisibilityPrefix); })) {
    const auto found = std::ranges::find(visible, core::kSolidReceiveShadows, &core::PropertyDescriptor::id);
    if (found != visible.end()) {
      receive_shadows = *found;
      visible.erase(found);
    }
  }
  for (std::size_t index = 0; index < visible.size(); ++index) {
    const auto& descriptor = *visible[index];
    if (descriptor.id.starts_with(core::kSolidVisibilityPrefix)) {
      // Ray visibility is one folded group of its own (ray_visibility_section.hpp).
      if (section == kCatcherSection) add_placements();
      section = "Visibility";
      std::vector<const core::PropertyDescriptor*> switches;
      for (; index < visible.size() && visible[index]->id.starts_with(core::kSolidVisibilityPrefix); ++index)
        switches.push_back(visible[index]);
      --index;
      form_->addRow(make_ray_visibility_section(rows_, refresh_, switches, receive_shadows, body_));
      continue;
    }
    const auto* definition = core::find_property_definition(descriptor.id);
    if (definition && section_of(descriptor) != section) {
      if (section == kCatcherSection) add_placements();
      section = section_of(descriptor);
      auto* title = new AttributeGroupTitle(text(section), body_);
      title->setObjectName(QStringLiteral("solid.section.") + text(section));
      form_->addRow(title);
    }
    if (index + 1 < visible.size()) {
      const auto& next = *visible[index + 1];
      const auto* next_definition = core::find_property_definition(next.id);
      if (descriptor.type == core::PropertyType::number && next.type == core::PropertyType::number &&
          definition && next_definition && definition->section == next_definition->section &&
          paired(descriptor.id, next.id)) {
        auto* row = new QHBoxLayout;
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(4);
        row->addWidget(rows_.number(descriptor, body_));
        row->addWidget(rows_.number(next, body_));
        form_->addRow(row);
        ++index;
        continue;
      }
    }
    rows_.add_row(*form_, descriptor);
  }
  if (section == kCatcherSection) add_placements();
  // Shape families can share a field while having different default values.
  // Reset each selected owner through the same authored-property edit path.
  for (auto* widget : body_->findChildren<QDoubleSpinBox*>()) {
    const auto name = widget->objectName();
    if (!name.startsWith(QStringLiteral("Solid_primitive3d."))) continue;
    if (auto* field = dynamic_cast<vecto::ui::ScrubbableDoubleSpinBox*>(widget)) {
      const auto id = name.mid(6).toStdString();
      field->setResetCallback([this, id] { reset_parametric_number(id); });
    }
  }
}

void SolidControls::reset_parametric_number(std::string_view property) {
  const auto specs = core::parametric_3d_numbers();
  const auto spec = std::ranges::find(specs, property, &core::Parametric3DNumber::id);
  if (spec == specs.end()) return;
  std::vector<core::TargetPropertyEdits> edits;
  for (const auto& owner : editor_.properties.animation_property_targets(property)) {
    const auto* primitive = editor_.session.document().find_primitive(owner);
    if (!primitive || primitive->kind != core::PrimitiveKind::parametric_3d) continue;
    const auto defaults = core::default_parametric_3d(primitive->parametric_3d.kind);
    edits.push_back({owner, {{std::string(property), defaults.*spec->member}}});
  }
  if (edits.empty() || !edit_.begin("Reset 3D Attribute")) return;
  if (!edit_.check(editor_.properties.stream_target_properties(edits))) {
    edit_.cancel();
    return;
  }
  edit_.commit();
}

void SolidControls::add_placements() {
  struct Preset { core::CatcherPlacement placement; const char* name; const char* tip; };
  static constexpr Preset presets[]{
      {core::CatcherPlacement::under, "Under", "Place the catcher once as a floor under the 3D objects"},
      {core::CatcherPlacement::behind, "Behind", "Place the catcher once as a wall behind the 3D objects"},
      {core::CatcherPlacement::left, "Left", "Place the catcher once as a wall left of the 3D objects"},
      {core::CatcherPlacement::right, "Right", "Place the catcher once as a wall right of the 3D objects"},
      {core::CatcherPlacement::top, "Top", "Place the catcher once as a ceiling above the 3D objects"}};
  auto* row = new QWidget(body_);
  row->setObjectName(QStringLiteral("CatcherPlacements"));
  auto* grid = new QGridLayout(row);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setSpacing(4);
  const bool enabled = editor_.solids.can_place_shadow_catchers();
  int index = 0;
  for (const auto& preset : presets) {
    auto* button = new QPushButton(QString::fromLatin1(preset.name), row);
    button->setObjectName(QStringLiteral("CatcherPlace") + QString::fromLatin1(preset.name));
    button->setAccessibleName(QStringLiteral("Place catcher ") + QString::fromLatin1(preset.name));
    button->setToolTip(QString::fromLatin1(preset.tip) +
                       QStringLiteral(" (selected 3D objects, else every 3D object of the artboard). "
                                      "It does not follow them afterwards."));
    button->setEnabled(enabled);
    const auto placement = preset.placement;
    connect(button, &QPushButton::clicked, this,
            [this, placement] { finish(editor_.solids.place_shadow_catchers(placement)); });
    grid->addWidget(button, index / 3, index % 3);
    ++index;
  }
  form_->addRow(QStringLiteral("Place"), row);
}

}  // namespace vecto::ui::windows
