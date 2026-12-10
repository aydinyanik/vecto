#include "numeric_field_factory.hpp"

namespace vecto::ui {

NumericField* make_numeric_field(const QString& label, double default_value,
                                        const NumericFieldSpec& spec, QWidget* parent) {
  auto* row = new NumericField(label, default_value, parent);
  auto* field = row->editor();
  if (!spec.object_name.isEmpty()) field->setObjectName(spec.object_name);
  field->setAccessibleName(spec.accessible_name.isEmpty() ? label : spec.accessible_name);
  field->setRange(spec.minimum, spec.maximum);
  field->setDecimals(spec.decimals);
  field->setSingleStep(spec.step);
  const double scrub = spec.scrub.value_or(spec.step);
  field->setScrubStep(scrub);
  field->setScrubModifierSteps(spec.fine.value_or(scrub / 10), spec.coarse.value_or(scrub * 10));
  if (spec.keyboard_tracking) field->setKeyboardTracking(*spec.keyboard_tracking);
  if (!spec.suffix.isEmpty()) field->setSuffix(spec.suffix);
  if (!spec.special_value_text.isEmpty()) field->setSpecialValueText(spec.special_value_text);
  if (spec.wrapping) field->setWrapping(true);
  return row;
}

}  // namespace vecto::ui
