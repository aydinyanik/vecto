#include "inspector_row_factory.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/color_commands.hpp"

#include "compact_appearance_color_control.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "object_reference_picker.hpp"
#include "fx_source_picker.hpp"
#include "vecto/core/mask_commands.hpp"
#include "vecto/core/mask_object.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QLineEdit>

#include <cmath>
#include <memory>

namespace vecto::ui::windows {

InspectorRowFactory::InspectorRowFactory(core::EditorServices& editor, InspectorRefresh& refresh,
    EditGesture& gesture, Names names, Default default_value, std::function<void()> changed,
    std::function<void()> preview, std::function<void(QString)> failed, Hooks hooks)
  : editor_(editor), refresh_(refresh), gesture_(gesture), names_(std::move(names)),
    default_(std::move(default_value)), changed_(std::move(changed)),
    preview_(std::move(preview)), failed_(std::move(failed)), hooks_(std::move(hooks)) {}

void InspectorRowFactory::add_row(QFormLayout& form, const core::PropertyDescriptor& descriptor) {
  switch (descriptor.type) {
    case core::PropertyType::number: form.addRow(number(descriptor, form.parentWidget())); break;
    case core::PropertyType::color: add_color(form, descriptor); break;
    case core::PropertyType::boolean: add_boolean(form, descriptor); break;
    case core::PropertyType::string: {
      auto* field = choice(descriptor, form.parentWidget());
      form.addRow(label(QString::fromStdString(descriptor.label), field, descriptor), field);
      break;
    }
    default: break;
  }
}

void InspectorRowFactory::add_text(QFormLayout& form,const core::PropertyDescriptor& descriptor) {
  auto* field=new QLineEdit(form.parentWidget());
  field->setObjectName(QString::fromStdString(descriptor.id));
  field->setAccessibleName(QString::fromStdString(descriptor.label));
  bind_reset(field,descriptor);
  decorate(field,descriptor);
  refresh_.bind(descriptor.id,[this,field,id=descriptor.id] {
    if(InspectorRefresh::preserve_pending_input(field,editor_))return;
    const auto* property=refresh_.property(id);
    const auto* value=property && property->common_value?std::get_if<std::string>(&*property->common_value):nullptr;
    const QSignalBlocker blocker(field);
    field->setText(value?QString::fromStdString(*value):QString{});
    field->setPlaceholderText(property && property->mixed?QString::fromUtf8("—"):QString{});
  });
  QObject::connect(field,&QLineEdit::editingFinished,field,[this,field,id=descriptor.id] {
    if(!field->isModified())return;
    field->setModified(false);
    const auto value=field->text().toStdString();
    finish(hooks_.commit?hooks_.commit(id,value):editor_.properties.set_properties({{id,value}},names_.edit));
  });
  form.addRow(label(QString::fromStdString(descriptor.label),field,descriptor),field);
}

const core::PropertyDefinition& InspectorRowFactory::definition_of(std::string_view id) const {
  if (hooks_.definition)
    if (const auto* definition = hooks_.definition(id)) return *definition;
  return *core::find_property_definition(id);
}

void InspectorRowFactory::finish(const core::ActionResult& result) {
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

bool InspectorRowFactory::stream(std::string_view id, double value) {
  if (!gesture_.begin(names_.stream) ||
      !gesture_.check(hooks_.stream?hooks_.stream(id,value):editor_.properties.stream_properties({{std::string(id), value}})))
    return false;
  preview_();
  return true;
}

void InspectorRowFactory::decorate(QWidget* field, const core::PropertyDescriptor& descriptor) {
  if (hooks_.decorate) hooks_.decorate(field, descriptor);
}

void InspectorRowFactory::set_tooltip(QWidget* field, const core::PropertyDefinition& definition) {
  if (!definition.tooltip.empty())
    field->setToolTip(QString::fromUtf8(definition.tooltip.data(),
                                        static_cast<qsizetype>(definition.tooltip.size())));
}

AnimationKeyButton* InspectorRowFactory::key(QWidget* field, QWidget* parent,
                                             const core::PropertyDescriptor& descriptor) {
  if (hooks_.binding)
    if (const auto binding = hooks_.binding(descriptor))
      return keys_.leading(editor_, field, *binding, changed_, failed_, parent);
  return authored_property_key(editor_, descriptor.id, changed_, failed_, field, parent,
                               descriptor.animatable);
}

vecto::ui::NumericField* InspectorRowFactory::number(const core::PropertyDescriptor& descriptor,
    QWidget* parent, QString short_label, std::function<void(std::optional<double>)> shown) {
  const auto& definition = definition_of(descriptor.id);
  const QString text = short_label.isEmpty() ? QString::fromStdString(descriptor.label)
                                             : std::move(short_label);
  const bool integral = definition.decimals == 0;
  const double scale = definition.display_scale;
  const auto fallback = default_(descriptor.id);
  const auto* default_number = fallback ? std::get_if<double>(&*fallback) : nullptr;
  auto* scrub = vecto::ui::make_numeric_field(text, (default_number ? *default_number : 0.0) * scale, {
      .accessible_name = names_.caption_names ? text : QString::fromStdString(descriptor.label),
      .minimum = definition.minimum * scale, .maximum = definition.maximum * scale,
      .decimals = definition.decimals, .step = definition.step * scale, .keyboard_tracking = false,
      .suffix = QString::fromUtf8(definition.unit.data(), static_cast<qsizetype>(definition.unit.size()))},
      parent);
  scrub->setObjectName(names_.number_row + QString::fromStdString(descriptor.id));
  auto* field = scrub->editor();
  if (!names_.number_field.isEmpty())
    field->setObjectName(names_.number_field + QString::fromStdString(descriptor.id));
  decorate(field, descriptor);
  // The last streamed value: a repeated value (rounding, slider echo) streams once.
  auto streamed = std::make_shared<std::optional<double>>();
  refresh_.bind(descriptor.id, [this, field, scale, streamed, shown, id = descriptor.id,
                              restore_generation = editor_.session.document_restore_generation()]() mutable {
    const auto* property = refresh_.property(id);
    const auto generation = editor_.session.document_restore_generation();
    const bool restored = restore_generation != generation;
    restore_generation = generation;
    // Preserve pending typing during ordinary refreshes, but document history
    // must replace it along with the cancellation baseline.
    if (const auto* line = field->findChild<QLineEdit*>();
        !restored && field->typingActive() && line && line->hasFocus() && line->isModified())
      return;
    const auto* number = property && property->common_value
        ? std::get_if<double>(&*property->common_value) : nullptr;
    const auto restore = number ? std::optional{*number * scale} : std::nullopt;
    {
      const QSignalBlocker blocker(field);
      set_numeric_mixed(*field, !property || property->mixed, restore);
    }
    streamed->reset();
    if (shown) shown(restore);
    field->setEditingCanceledCallback([this, field, restore, streamed, shown] {
      {
        const QSignalBlocker blocker(field);
        set_numeric_mixed(*field, !restore.has_value(), restore);
      }
      if (shown) shown(restore);
      streamed->reset();
      gesture_.cancel();
    });
  });
  QObject::connect(field, &QDoubleSpinBox::valueChanged, field,
                   [this, id = descriptor.id, integral, scale, streamed](double raw) {
    const double value = integral ? std::round(raw / scale) : raw / scale;
    if (!gesture_) streamed->reset();
    if (*streamed && **streamed == value) return;
    if (stream(id, value)) *streamed = value;
  });
  QObject::connect(field, &QDoubleSpinBox::editingFinished, field, [this, field, integral, streamed] {
    if (integral) field->setValue(std::round(field->value()));
    gesture_.commit();
    streamed->reset();
  });
  if (auto* binding = key(field, scrub, descriptor)) {
    if (names_.commit_before_key) binding->setBeforeCommand([this] { gesture_.commit(); });
    scrub->setLeadingWidget(binding);
  }
  set_tooltip(field, definition);
  return scrub;
}

void InspectorRowFactory::add_color(QFormLayout& form, const core::PropertyDescriptor& descriptor) {
  const auto id = descriptor.id;
  auto* control = new CompactAppearanceColorControl(QString::fromStdString(id), false,
    {[this] {
       return !editor_.session.transaction_active() && gesture_.begin(names_.color);
     }, [this, id](core::Color color) {
       if (gesture_.check(editor_.properties.stream_properties({{id, color}}))) preview_();
     }, [this] { gesture_.commit(); }, [this] { gesture_.cancel(); }, {}}, form.parentWidget());
  decorate(control,descriptor);
  const auto addresses=[this, id] {
    if (hooks_.binding)
      if (const auto binding=hooks_.binding(*refresh_.property(id)); binding && binding->addresses) return binding->addresses();
    std::vector<core::AnimationPropertyAddress> addresses;
    for (const auto& owner : editor_.properties.animation_property_targets(id))
      if (core::animatable_property_type(editor_.session.document(), owner, id) == core::AnimationValueType::color)
        addresses.push_back({owner, id});
    return addresses;
  };
  control->configureExposure(editor_, addresses, preview_, failed_);
  control->setSamplePreview([this,addresses](core::Color sampled) {
    std::vector<core::AnimationSample> colors;
    for(const auto& address:addresses()) {
      const auto value=core::animation_base_value(editor_.session.displayed_document(),address.owner,address.property);
      if(!value || !std::holds_alternative<core::Color>(*value))continue;
      auto next=sampled;next.alpha=std::get<core::Color>(*value).alpha;
      colors.push_back({{},address.owner,address.property,next});
    }
    if(gesture_.check(editor_.colors.edit_color_values(colors,names_.color)))preview_();
  });
  // A cancelled sampler gesture can restore the unchanged descriptor while
  // leaving a local preview in the composite. Reconcile it on retained refresh.
  refresh_.bind_sampled([this, control, id] {
    const auto* property = refresh_.property(id);
    if (property->common_value) control->setColor(std::get<core::Color>(*property->common_value));
    control->setMixedColor(property->mixed);
  });
  if (const auto value = default_(id); value && std::holds_alternative<core::Color>(*value))
    control->setDefaultValue(std::get<core::Color>(*value));
  form.addRow(label(QString::fromStdString(descriptor.label), control, descriptor), control);
}

QWidget* InspectorRowFactory::label(QString text, QWidget* field,
                                    const core::PropertyDescriptor& descriptor) {
  QWidget* row = nullptr;
  if (hooks_.binding)
    if (const auto binding = hooks_.binding(descriptor))
      row = keys_.label(editor_, field, text, *binding, changed_, failed_, field->parentWidget());
  if (!row)
    row = authored_property_label(editor_, descriptor.id, std::move(text), field,
        field->parentWidget(), descriptor.animatable, changed_, failed_);
  if (!names_.label.isEmpty())
    row->setObjectName(names_.label + QString::fromStdString(descriptor.id));
  if (names_.commit_before_key)
    for (auto* child : row->findChildren<QWidget*>())
      if (auto* binding = dynamic_cast<AnimationKeyButton*>(child))
        binding->setBeforeCommand([this] { gesture_.commit(); });
  return row;
}

void InspectorRowFactory::bind_reset(QWidget* field, const core::PropertyDescriptor& descriptor) {
  auto value = default_(descriptor.id);
  if (!value) return;
  bind_property_reset(field, [this, id = descriptor.id, value = std::move(*value)] {
    finish(hooks_.commit ? hooks_.commit(id, value) : editor_.properties.set_properties({{id, value}}, names_.reset));
  });
}

QWidget* InspectorRowFactory::add_boolean(QFormLayout& form, const core::PropertyDescriptor& descriptor,
                                          QString caption) {
  if (caption.isEmpty()) caption = QString::fromStdString(descriptor.label);
  auto* field = boolean(descriptor, form.parentWidget(), caption, false);
  form.addRow(label(caption, field, descriptor), field);
  if (names_.center_checks) form.setAlignment(field, Qt::AlignVCenter);
  return field;
}

QWidget* InspectorRowFactory::check(const core::PropertyDescriptor& descriptor, QWidget* parent, QString caption) {
  if (caption.isEmpty()) caption = QString::fromStdString(descriptor.label);
  auto* field = boolean(descriptor, parent, caption, true);
  (void)key(field, parent, descriptor);  // non-visual: Alt-click keys and animation state on the field
  return field;
}

QWidget* InspectorRowFactory::boolean(const core::PropertyDescriptor& descriptor, QWidget* parent,
                                      const QString& caption, bool inline_caption) {
  const auto& definition = definition_of(descriptor.id);
  auto* field = new MixedStateCheckBox(inline_caption ? caption : QString{}, parent);
  field->setObjectName(names_.check + QString::fromStdString(descriptor.id));
  bind_reset(field, descriptor);
  field->setAccessibleName(names_.caption_names ? caption : QString::fromStdString(descriptor.label));
  set_tooltip(field, definition);
  decorate(field, descriptor);
  refresh_.bind(descriptor.id, [this, field, id = descriptor.id] {
    const QSignalBlocker blocker(field);
    const auto* property = refresh_.property(id);
    const auto* value = property && property->common_value ? std::get_if<bool>(&*property->common_value) : nullptr;
    const bool mixed = !property || property->mixed || !value;
    field->setTristate(mixed);
    field->setCheckState(mixed ? Qt::PartiallyChecked : *value ? Qt::Checked : Qt::Unchecked);
  });
  QObject::connect(field, &QCheckBox::clicked, field, [this, field, id = descriptor.id] {
    finish(hooks_.commit ? hooks_.commit(id, field->isChecked()) : editor_.properties.set_properties({{id, field->isChecked()}}, names_.edit));
  });
  return field;
}

QWidget* InspectorRowFactory::reference(const core::PropertyDescriptor& descriptor, QWidget* parent, QString caption) {
  const auto name = names_.choice + QString::fromStdString(descriptor.id);
  auto* field = descriptor.id == core::kMaskObjectSource
      ? make_fx_source_picker(editor_, parent, name, caption.isEmpty() ? QString::fromStdString(descriptor.label) : caption,
          &core::EffectProperties::mask_source, [this](const core::EffectProperties& patch) {
            finish(editor_.masks.set_source(*patch.mask_source, patch.branch_source));
          })
      : make_object_reference_picker(editor_, parent, name,
      caption.isEmpty() ? QString::fromStdString(descriptor.label) : caption,
      [this, id = descriptor.id](std::optional<core::Uuid> value) {
        finish(editor_.properties.set_properties({{id, value ? value->text() : std::string{}}}, names_.edit));
      });
  bind_reset(field, descriptor);
  decorate(field, descriptor);
  refresh_.bind_sampled([this, field, id = descriptor.id] {
    const auto* property = refresh_.property(id);
    const auto* value = property && property->common_value ? std::get_if<std::string>(&*property->common_value) : nullptr;
    field->setReference(value && !value->empty() ? std::optional{core::Uuid{*value}} : std::nullopt);
    field->setMixed(!property || property->mixed || !value);
  });
  return field;
}

QComboBox* InspectorRowFactory::choice(const core::PropertyDescriptor& descriptor, QWidget* parent,
                                       std::vector<std::pair<QString, QString>> items,
                                       std::string edit, QString caption) {
  auto* field = new QComboBox(parent);
  field->setObjectName(names_.choice + QString::fromStdString(descriptor.id));
  bind_reset(field, descriptor);
  field->setAccessibleName(names_.caption_names && !caption.isEmpty()
      ? caption : QString::fromStdString(descriptor.label));
  decorate(field, descriptor);
  if (items.empty())
    for (const auto& option : definition_of(descriptor.id).options)
      items.emplace_back(QString::fromStdString(option.value), QString::fromStdString(option.label));
  for (const auto& [value, text] : items) field->addItem(text, value);
  refresh_.bind(descriptor.id, [this, field, id = descriptor.id] {
    set_combo_choice(*field, refresh_.property(id));
  });
  QObject::connect(field, &QComboBox::activated, field,
                   [this, field, id = descriptor.id, edit = edit.empty() ? names_.edit : std::move(edit)](int index) {
    const auto value=field->itemData(index).toString().toStdString();
    finish(hooks_.commit ? hooks_.commit(id,value) : editor_.properties.set_properties({{id,value}}, edit));
  });
  return field;
}

}  // namespace vecto::ui::windows
