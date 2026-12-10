#include "gradient_context_bar.hpp"

#include "../system_cursor.hpp"
#include "../numeric_field.hpp"
#include "../windows/component_animation_controls.hpp"
#include "../windows/idle_prebuilder.hpp"
#include "../windows/inspector_refresh.hpp"
#include "../windows/fill_settings_controls.hpp"
#include "../windows/stroke_settings_controls.hpp"
#include "../windows/noise_animation_controls.hpp"
#include "../windows/noise_settings_control.hpp"
#include "../windows/object_reference_picker.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/material_animation.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QAbstractItemView>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

namespace vecto_desktop {

using namespace vecto::ui::windows;
using vecto::ui::system_cursor;

GradientContextBar::GradientContextBar(DesktopShell& shell, OpenAppearance open_appearance, QWidget* parent)
    : QFrame(parent), shell_(shell), editor_(shell.editor()), canvas_(&shell.canvas()),
      open_appearance_(std::move(open_appearance)) {
  setObjectName(QStringLiteral("GradientToolContext"));
  setAttribute(Qt::WA_StyledBackground, true);
  setAttribute(Qt::WA_NoMousePropagation, true);
  // The canvas owns the crosshair while the Gradient tool is active, but UI
  // descendants must retain their normal widget-specific cursors.
  setCursor(system_cursor(Qt::ArrowCursor));
  hide();
  auto* gradient_row = new QHBoxLayout(this);
  gradient_row->setContentsMargins(8, 2, 8, 2); gradient_row->setSpacing(7);
  gradient_context_label_ = new QLabel(QStringLiteral("Gradient"), this);
  gradient_row->addWidget(gradient_context_label_);
  gradient_type_ = new QComboBox(this);
  gradient_type_->setObjectName(QStringLiteral("GradientToolType"));
  gradient_type_->setAccessibleName(QStringLiteral("Gradient tool type"));
  FillSettingsControls::populateMaterialTypes(*gradient_type_);
  gradient_type_->setMinimumWidth(120); gradient_type_->setMaximumWidth(148);
  gradient_row->addWidget(gradient_type_);
  const auto compact_combo = [this, gradient_row](
      QString label, QString name, QComboBox*& field) {
    auto* group = new QWidget(this);
    auto* layout = new QHBoxLayout(group);
    layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(4);
    layout->addWidget(new QLabel(label, group));
    field = new QComboBox(group); field->setObjectName(name);
    field->setAccessibleName(label); layout->addWidget(field);
    gradient_row->addWidget(group); return group;
  };
  gradient_mapping_group_ = compact_combo(
      QStringLiteral("Mapping"), QStringLiteral("GradientToolMapping"), gradient_mapping_);
  gradient_mapping_->addItem(QStringLiteral("Object"),
      static_cast<int>(vecto::core::MappingSpace::object_bounds));
  gradient_mapping_->addItem(QStringLiteral("Canvas"),
      static_cast<int>(vecto::core::MappingSpace::world));
  gradient_spread_group_ = compact_combo(
      QStringLiteral("Spread"), QStringLiteral("GradientToolSpread"), gradient_spread_);
  gradient_spread_->addItem(QStringLiteral("Pad"),
      static_cast<int>(vecto::core::GradientExtendMode::pad));
  gradient_spread_->addItem(QStringLiteral("Repeat"),
      static_cast<int>(vecto::core::GradientExtendMode::repeat));
  gradient_spread_->addItem(QStringLiteral("Reflect"),
      static_cast<int>(vecto::core::GradientExtendMode::reflect));
  noise_slot_ = new QHBoxLayout;
  noise_slot_->setContentsMargins(0, 0, 0, 0);
  gradient_row->addLayout(noise_slot_);
  IdlePrebuilder::shared().enqueue(this, [this] { (void)noise_settings(); });
  gradient_sdf_group_ = new QWidget(this);
  auto* sdf_row = new QHBoxLayout(gradient_sdf_group_);
  sdf_row->setContentsMargins(0, 0, 0, 0); sdf_row->setSpacing(5);
  gradient_sdf_distance_ = new vecto::ui::ScrubbableDoubleSpinBox(gradient_sdf_group_);
  gradient_sdf_distance_->setObjectName(QStringLiteral("GradientToolSdfDistance"));
  gradient_sdf_distance_->setAccessibleName(QStringLiteral("SDF gradient distance"));
  gradient_sdf_distance_->setFieldLabel(QStringLiteral("Distance"));
  gradient_sdf_distance_->setRange(0.001, 1000000.0);
  gradient_sdf_distance_->setDefaultValue(vecto::core::FillMaterialIntent{}.distance);
  gradient_sdf_distance_->setDecimals(2); gradient_sdf_distance_->setMinimumWidth(78);
  sdf_row->addWidget(gradient_sdf_distance_);
  gradient_sdf_source_ = new ObjectReferencePicker({
      [this](std::optional<vecto::core::Uuid> source) {
        const auto selection = canvas_->gradient_tool_selection();
        if (!selection) return;
        const auto result = editor_.appearance.set_sdf_source({*selection}, std::move(source));
        if (!result.ok) command_failed(QString::fromStdString(result.message));
        else { canvas_->submit_scene(); sync_panels(); }
      },
      [this](const vecto::core::Uuid& source) {
        return QString::fromStdString(std::string(editor_.session.document().name_of(source)));
      },
      [this](QPoint global) { return canvas_->object_reference_at_global(global); }},
      gradient_sdf_group_);
  gradient_sdf_source_->setMinimumWidth(230);
  sdf_row->addWidget(gradient_sdf_source_);
  const auto sdf_offset_field = [this](QString name, QString label) {
    auto* field = new vecto::ui::ScrubbableDoubleSpinBox(gradient_sdf_group_);
    field->setObjectName(std::move(name));
    field->setAccessibleName(QStringLiteral("SDF gradient ") + label.toLower());
    field->setFieldLabel(std::move(label));
    field->setRange(-1000000.0, 1000000.0);
    field->setDecimals(3); field->setSingleStep(1.0); field->setScrubStep(1.0);
    field->setDefaultValue(0.0); field->setMinimumWidth(92);
    return field;
  };
  gradient_sdf_offset_x_ = sdf_offset_field(
      QStringLiteral("GradientToolSdfOffsetX"), QStringLiteral("Offset X"));
  gradient_sdf_offset_y_ = sdf_offset_field(
      QStringLiteral("GradientToolSdfOffsetY"), QStringLiteral("Offset Y"));
  sdf_row->addWidget(gradient_sdf_offset_x_);
  sdf_row->addWidget(gradient_sdf_offset_y_);
  gradient_row->addWidget(gradient_sdf_group_);
  // The quick toolbar edits the same active material as the Appearance editor.
  // Resolve its owner/entry at the gesture, including shared Style targets.
  for (const auto& [field, name] : std::initializer_list<std::pair<QWidget*, const char*>>{
      {gradient_type_, "type"}, {gradient_mapping_, "mapping_space"},
      {gradient_spread_, "extend"}, {gradient_sdf_distance_, "distance"},
      {gradient_sdf_offset_x_, "sdf_offset.x"}, {gradient_sdf_offset_y_, "sdf_offset.y"},
      {gradient_sdf_source_, "sdf_source"}}) {
    auto* binding = bind_authored_key(editor_, {.animatable = true,
        .label = field->accessibleName(), .addresses = [this, name] {
          std::vector<vecto::core::AnimationPropertyAddress> addresses;
          if (const auto selection = canvas_->gradient_tool_selection()) {
            const bool path=canvas_->gradient_tool_targets_stroke();
            const auto field=path && std::string_view(name)=="type"?"mode":name;
            const auto property=path?vecto::core::path_material_animation_property(selection->entry,field):
                vecto::core::material_animation_property(selection->entry,field);
            if(vecto::core::animatable_property_type(editor_.session.document(),selection->target.id,property))
              addresses.push_back({selection->target.id,property});
          }
          return addresses;
        }}, [this] { canvas_->submit_scene(); sync_panels(); },
        [this](QString error) { command_failed(error); }, field, this);
    binding->hide();
  }
  gradient_appearance_settings_ = new QPushButton(this);
  gradient_appearance_settings_->setObjectName(
      QStringLiteral("GradientToolAppearanceSettings"));
  set_icon_button(gradient_appearance_settings_, u"sliders-vertical",
                  QStringLiteral("Open Appearance Editor"), {17, 17});
  gradient_appearance_settings_->setFixedSize(30, 30);
  connect(gradient_appearance_settings_, &QPushButton::clicked, this, [this] {
    open_appearance_(*gradient_appearance_settings_, canvas_->gradient_tool_targets_stroke() ?
        vecto::core::AppearanceEntryKind::stroke : vecto::core::AppearanceEntryKind::fill);
  });
  gradient_row->addWidget(gradient_appearance_settings_);
  // Keep the label and type selector anchored when mode-specific fields hide.
  // Any space left by the previous toolbar geometry belongs after the controls.
  gradient_row->addStretch();
  gradient_type_->view()->setMouseTracking(true);
  gradient_type_->view()->installEventFilter(this);
  gradient_type_->view()->viewport()->installEventFilter(this);
  connect(gradient_type_, &QComboBox::highlighted, this, [this](int index) {
    const auto type = static_cast<vecto::core::FillMaterialType>(
        gradient_type_->itemData(index).toInt());
    canvas_->preview_gradient_tool_type(type);
    const bool sdf = type == vecto::core::FillMaterialType::sdf_gradient;
    gradient_mapping_group_->setVisible(!sdf && type != vecto::core::FillMaterialType::freeform_gradient);
    show_noise_settings(type == vecto::core::FillMaterialType::noise);
    gradient_sdf_group_->setVisible(sdf);
    if (const auto material = canvas_->gradient_tool_material()) {
      if (type == vecto::core::FillMaterialType::noise)
        noise_settings()->setSettings(material->noise);
      if (sdf) {
        const QSignalBlocker distance_blocker(gradient_sdf_distance_);
        const QSignalBlocker offset_x_blocker(gradient_sdf_offset_x_);
        const QSignalBlocker offset_y_blocker(gradient_sdf_offset_y_);
        gradient_sdf_distance_->setValue(material->distance);
        gradient_sdf_offset_x_->setValue(material->sdf_offset.x);
        gradient_sdf_offset_y_->setValue(material->sdf_offset.y);
        gradient_sdf_source_->setReference(material->sdf_source);
      }
    }
    shell_.apply_layout();
  });
  connect(gradient_type_, &QComboBox::activated, this, [this](int index) {
    canvas_->commit_gradient_tool_type_preview(
        static_cast<vecto::core::FillMaterialType>(
            gradient_type_->itemData(index).toInt()));
  });
  connect(gradient_mapping_, &QComboBox::activated, this, [this](int index) {
    const auto selection = canvas_->gradient_tool_selection();
    if (!selection) return;
    vecto::core::MaterialProperties properties;
    properties.mapping_space=static_cast<vecto::core::MappingSpace>(gradient_mapping_->itemData(index).toInt());
    const auto result=canvas_->set_gradient_tool_properties(properties,"Set Gradient Mapping Space");
    if (!result.ok) command_failed(QString::fromStdString(result.message));
    else { canvas_->submit_scene(); sync_panels(); }
  });
  connect(gradient_spread_, &QComboBox::activated, this, [this](int index) {
    const auto selection = canvas_->gradient_tool_selection();
    if (!selection) return;
    vecto::core::MaterialProperties properties;
    properties.extend = static_cast<vecto::core::GradientExtendMode>(
        gradient_spread_->itemData(index).toInt());
    const auto result = canvas_->set_gradient_tool_properties(properties,"Set Gradient Spread");
    if (!result.ok) command_failed(QString::fromStdString(result.message));
    else { canvas_->submit_scene(); sync_panels(); }
  });
  const auto connect_sdf_field = [this](
      vecto::ui::ScrubbableDoubleSpinBox* field, const char* transaction,
      std::function<vecto::core::MaterialProperties(double)> properties_for) {
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this,
        [this, transaction, properties_for = std::move(properties_for)](double value) {
          if (refreshing_ || shell_.syncing()) return;
          const auto selection = canvas_->gradient_tool_selection();
          if (!selection || (!editor_.session.transaction_active() &&
              !editor_.session.begin_transaction(transaction).ok)) return;
          const auto result = editor_.appearance.set_material_properties(
              {*selection}, properties_for(value), transaction);
          if (!result.ok) command_failed(QString::fromStdString(result.message));
          else canvas_->submit_scene();
        });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] {
      if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
      sync_panels();
    });
    field->setEditingCanceledCallback([this] {
      if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
      canvas_->submit_scene(); sync_panels();
    });
  };
  connect_sdf_field(gradient_sdf_distance_, "Set SDF Gradient Distance",
      [](double value) {
        vecto::core::MaterialProperties properties; properties.distance = value;
        return properties;
      });
  connect_sdf_field(gradient_sdf_offset_x_, "Set SDF Gradient Offset",
      [](double value) {
        vecto::core::MaterialProperties properties;
        properties.sdf_offset_x = value;
        return properties;
      });
  connect_sdf_field(gradient_sdf_offset_y_, "Set SDF Gradient Offset",
      [](double value) {
        vecto::core::MaterialProperties properties;
        properties.sdf_offset_y = value;
        return properties;
      });
}

void GradientContextBar::refresh() {
  const bool active = canvas_->gradient_tool_active();
  setVisible(active);
  if (!active) return;
  const bool was_refreshing = refreshing_;
  refreshing_ = true;
  raise();
  const auto material = canvas_->gradient_tool_material();
  const auto selected_type = material ? material->type : canvas_->gradient_tool_type();
  const bool legacy_noise = selected_type == vecto::core::FillMaterialType::perlin_fbm ||
      selected_type == vecto::core::FillMaterialType::worley;
  const auto displayed_type = legacy_noise
      ? vecto::core::FillMaterialType::noise : selected_type;
  const bool sdf = displayed_type == vecto::core::FillMaterialType::sdf_gradient;
  const bool noise = displayed_type == vecto::core::FillMaterialType::noise;
  const QSignalBlocker type_blocker(gradient_type_);
  const QSignalBlocker mapping_blocker(gradient_mapping_);
  const QSignalBlocker spread_blocker(gradient_spread_);
  const bool stroke = canvas_->gradient_tool_targets_stroke();
  if (gradient_type_->property("strokeModes").toBool() != stroke) {
    gradient_type_->clear();
    if (stroke) {
      StrokeSettingsControls::populateGradientModes(*gradient_type_);
      for (int index = 0; index < gradient_type_->count(); ++index) {
        const auto mode = static_cast<vecto::core::PathGradientMode>(
            gradient_type_->itemData(index).toInt());
        gradient_type_->setItemData(index,
            static_cast<int>(vecto::core::path_gradient_material_type(mode)));
      }
    } else {
      FillSettingsControls::populateMaterialTypes(*gradient_type_);
    }
    gradient_type_->setProperty("strokeModes", stroke);
  }
  gradient_type_->setCurrentIndex(gradient_type_->findData(
      static_cast<int>(displayed_type)));
  gradient_mapping_group_->setVisible(!sdf && !noise && displayed_type != vecto::core::FillMaterialType::freeform_gradient);
  gradient_spread_group_->setVisible(material.has_value() && displayed_type != vecto::core::FillMaterialType::freeform_gradient);
  show_noise_settings(noise);
  gradient_sdf_group_->setVisible(sdf);
  if (material) {
    gradient_mapping_->setCurrentIndex(gradient_mapping_->findData(
        static_cast<int>(material->mapping_space)));
    gradient_spread_->setCurrentIndex(gradient_spread_->findData(
        static_cast<int>(material->extend)));
    if (noise) {
      auto settings = material->noise;
      if (selected_type == vecto::core::FillMaterialType::perlin_fbm) {
        settings.family = vecto::core::ScalarNoiseFamily::perlin;
        settings.frequency = material->scale; settings.octaves = material->octaves;
        settings.roughness = material->gain;
        settings.seed = static_cast<std::int32_t>(material->seed);
      } else if (selected_type == vecto::core::FillMaterialType::worley) {
        settings.family = vecto::core::ScalarNoiseFamily::cellular;
        settings.cellular_output = vecto::core::ScalarNoiseCellularOutput::f1;
        settings.frequency = material->scale;
        settings.seed = static_cast<std::int32_t>(material->seed);
      }
      noise_settings()->setSettings(settings);
    }
    gradient_sdf_distance_->setValue(material->distance);
    gradient_sdf_offset_x_->setValue(material->sdf_offset.x);
    gradient_sdf_offset_y_->setValue(material->sdf_offset.y);
    gradient_sdf_source_->setReference(material->sdf_source);
  }
  InspectorRefresh::refresh_animation(this);
  refreshing_ = was_refreshing;
}

NoiseSettingsControl* GradientContextBar::noise_settings() {
  if (gradient_noise_settings_) return gradient_noise_settings_;
  gradient_noise_settings_ = new NoiseSettingsControl({
      [this] {
        return editor_.session.transaction_active() ||
            editor_.session.begin_transaction("Edit Gradient Noise").ok;
      },
      [this](const vecto::core::ScalarNoiseSettings&) {
        const auto selection = canvas_->gradient_tool_selection();
        if (!selection) return;
        vecto::core::MaterialProperties properties;
        properties.noise_settings = gradient_noise_settings_->changedProperties();
        const auto result = canvas_->set_gradient_tool_properties(properties,"Edit Gradient Noise");
        if (!result.ok) command_failed(QString::fromStdString(result.message));
        else { canvas_->submit_scene(); canvas_->update_overlays(); }
      },
      [this] {
        if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
        canvas_->submit_scene();
        sync_panels();
      },
      [this] {
        if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
        canvas_->submit_scene(); sync_panels();
      }}, this);
  bind_noise_animation(*gradient_noise_settings_,editor_,[this](std::string_view field) {
    std::vector<vecto::core::AnimationPropertyAddress> result;
    if(const auto selection=canvas_->gradient_tool_selection()) result.push_back({selection->target.id,
      vecto::core::material_noise_animation_property(selection->entry,field)});
    return result;
  },[this]{canvas_->submit_scene(); sync_panels();},[this](QString error){command_failed(error);});
  // Hidden until a Noise gradient shows it, also when idle time builds it under a shown bar.
  gradient_noise_settings_->hide();
  noise_slot_->addWidget(gradient_noise_settings_);
  return gradient_noise_settings_;
}

void GradientContextBar::show_noise_settings(bool visible) {
  if (visible) noise_settings()->show();
  else if (gradient_noise_settings_) gradient_noise_settings_->hide();
}

bool GradientContextBar::eventFilter(QObject* watched, QEvent* event) {
  if (watched == gradient_type_->view()->viewport() &&
      event->type() == QEvent::Leave) {
    canvas_->revert_gradient_tool_type_preview();
    const QSignalBlocker blocker(gradient_type_);
    const auto material = canvas_->gradient_tool_material();
    const auto applied = material ? material->type : canvas_->gradient_tool_type();
    const auto displayed = applied == vecto::core::FillMaterialType::perlin_fbm ||
        applied == vecto::core::FillMaterialType::worley
        ? vecto::core::FillMaterialType::noise : applied;
    gradient_type_->setCurrentIndex(gradient_type_->findData(
        static_cast<int>(displayed)));
    const bool sdf = displayed == vecto::core::FillMaterialType::sdf_gradient;
    gradient_mapping_group_->setVisible(!sdf && displayed != vecto::core::FillMaterialType::freeform_gradient);
    show_noise_settings(
        displayed == vecto::core::FillMaterialType::noise);
    gradient_sdf_group_->setVisible(sdf);
    shell_.apply_layout();
    gradient_type_->view()->setCurrentIndex({});
  }
  if (watched == gradient_type_->view() &&
      event->type() == QEvent::Hide) {
    QTimer::singleShot(0, this, [this] {
      canvas_->cancel_gradient_tool_type_preview();
    });
  }
  return QFrame::eventFilter(watched, event);
}

void GradientContextBar::sync_panels() { shell_.sync_panels({}); }

void GradientContextBar::command_failed(const QString& error) { shell_.show_warning(error); }

}  // namespace vecto_desktop
