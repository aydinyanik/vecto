#include "layer_3d_controls.hpp"
#include "object_reference_picker.hpp"

#include "attribute_group_header.hpp"
#include "attribute_tooltips.hpp"
#include "property_reset.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/solid_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>

namespace vecto::ui::windows {
namespace {

// Related numbers share a row when the registry lists them next to each other.
bool paired(std::string_view first, std::string_view second) {
  static constexpr std::array<std::array<std::string_view, 2>, 4> pairs{{
      {core::kLayer3DAdaptiveThreshold, core::kLayer3DAdaptiveMinSamples},
      {core::kLayer3DDiffuseBounces, core::kLayer3DReflectionBounces},
      {core::kLayer3DRefractionBounces, core::kLayer3DVolumeBounces},
      {core::kLayer3DEnvironmentExposure, core::kLayer3DEnvironmentRotation}}};
  return std::ranges::any_of(pairs, [&](const auto& pair) { return pair[0] == first && pair[1] == second; });
}

// Read defaults through the same authored descriptors as sampling, from a
// disposable default owner rather than any selected or sampled document value.
std::optional<core::PropertyValue> settings_default(std::string_view id) {
  static const auto defaults = [] {
    core::Document document;
    const auto owner = document.create_group({document.artboard().id, {}, 0});
    (void)document.layers_3d.set(core::Layer3DIntent{.owner=owner});
    return std::pair{std::move(document), owner};
  }();
  const auto value = core::animation_base_value(defaults.first, defaults.second, id);
  if (!value) return std::nullopt;
  if (const auto* number = std::get_if<double>(&*value)) return *number;
  if (const auto* toggle = std::get_if<bool>(&*value)) return *toggle;
  if (const auto* choice = std::get_if<std::string>(&*value)) return *choice;
  return std::nullopt;
}

QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

}  // namespace

Layer3DControls::Layer3DControls(core::EditorServices& editor, std::function<void()> changed,
                                             std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      rows_{editor_, refresh_, edit_,
            {.number_row = QStringLiteral("Layer3DField_"), .number_field = QStringLiteral("Layer3D_"),
             .check = QStringLiteral("Layer3D_"), .choice = QStringLiteral("Layer3D_"), .label = {},
             .stream = "Edit Layer 3D Setting", .color = "Edit Layer 3D Setting",
             .edit = "Edit Layer 3D Setting", .reset = "Reset Layer 3D Setting",
              .commit_before_key = true},
            [](std::string_view id) { return settings_default(id); },
            [this] { changed_(); },
            [this] { changed_(); },
            [this](QString message) { failed_(std::move(message)); }} {
  setObjectName(QStringLiteral("Layer3DControls"));
  setAccessibleName(QStringLiteral("Layer 3D settings"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(4);
  body_ = new QWidget(this);
  form_ = new QFormLayout(body_);
  form_->setContentsMargins(4, 4, 4, 4);
  form_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form_->setAlignment(Qt::AlignTop);
  outer->addWidget(body_);
  outer->addStretch(1);
  refresh();
}

void Layer3DControls::finish(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_();
}

void Layer3DControls::refresh() {
  if (edit_ && editor_.session.transaction_active()) return;
  // History or navigation may have completed a transaction outside this page.
  edit_.release();
  static constexpr std::array<std::string_view, 1> prefixes{core::kLayer3DPrefix};
  auto descriptors = editor_.properties.common_properties({}, prefixes);
  setVisible(!descriptors.empty());
  // The picker's choices and current image are structural: rebuild when they change.
  std::vector<std::string> structure;
  // Only Image changes the row layout. Animated changes between bundled
  // environments update the retained choice without replacing every field.
  for (const auto& descriptor : descriptors) {
    if (descriptor.id != core::kLayer3DEnvironment) continue;
    const auto* source = descriptor.common_value && !descriptor.mixed
        ? std::get_if<std::string>(&*descriptor.common_value) : nullptr;
    structure.emplace_back(!source || *source == core::environment_source_name(core::EnvironmentSource::image)
        ? "environment-image-visible" : "environment-image-hidden");
  }
  const auto& document = editor_.session.document();
  for (const auto& image : document.raster.images())
    if (!image.video) structure.push_back(image.id.text() + '\n' + std::string(document.name_of(image.id)));
  for (const auto& owner : editor_.session.inspected_selection().ordered)
    if (const auto* stored = document.layers_3d.find(owner))
      structure.push_back(owner.text() + ":" + (stored->environment_image ? stored->environment_image->text() : ""));
  if (refresh_.update(editor_, std::move(descriptors), std::move(structure), true)) {
    InspectorRefresh::refresh_animation(body_);
    return;
  }
  // Rows are rebuilt from scratch; take items while the layout still holds them.
  while (form_->rowCount() > 0) {
    const auto taken = form_->takeRow(form_->rowCount() - 1);
    for (auto* item : {taken.labelItem, taken.fieldItem}) {
      if (!item) continue;
      // Paired rows are nested layouts; their fields go with them.
      if (auto* nested = item->layout())
        while (nested->count() > 0) {
          auto* child = nested->takeAt(0);
          if (auto* widget = child->widget()) { widget->hide(); widget->deleteLater(); }
          delete child;
        }
      if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
      delete item;
    }
  }
  std::string_view section;
  const auto& properties = refresh_.properties();
  for (std::size_t index = 0; index < properties.size(); ++index) {
    const auto& descriptor = properties[index];
    const auto* definition = core::find_property_definition(descriptor.id);
    if (definition && definition->section != section) {
      section = definition->section;
      auto* title = new AttributeGroupTitle(text(section), body_);
      title->setObjectName(QStringLiteral("layer_3d.section.") + text(section));
      form_->addRow(title);
    }
    if (index + 1 < properties.size()) {
      const auto& next = properties[index + 1];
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
    if (descriptor.id == core::kLayer3DEnvironment) add_environment_image();
  }
}

void Layer3DControls::add_environment_image() {
  // Shown while the Environment is Image (or mixed across keys being edited).
  const auto source = refresh_.value(core::kLayer3DEnvironment);
  const auto* name = source ? std::get_if<std::string>(&*source) : nullptr;
  if (name && *name != core::environment_source_name(core::EnvironmentSource::image)) return;
  const auto& document = editor_.session.document();
  auto* picker = make_object_reference_picker(editor_, body_, "layer_3d.environment_image", "Environment Image",
      [this](std::optional<core::Uuid> source) { finish(editor_.solids.set_environment_image(source)); });
  picker->setToolTip(attribute_tooltip(picker->objectName()));
  std::optional<core::Uuid> current_image;
  bool first = true, mixed = false;
  for (const auto& owner : editor_.session.inspected_selection().ordered) {
    const auto* settings = document.layers_3d.find(owner);
    if (!settings) continue;
    if (first) { current_image = settings->environment_image; first = false; }
    else mixed = mixed || current_image != settings->environment_image;
  }
  picker->setReference(current_image); picker->setMixed(mixed);
  bind_property_reset(picker, [this] { finish(editor_.solids.set_environment_image(std::nullopt)); });
  form_->addRow(QStringLiteral("Environment Image"), picker);
}

}  // namespace vecto::ui::windows
