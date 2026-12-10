#include "slice001_controls.hpp"
#include "vecto/core/property_commands.hpp"

namespace vecto::ui::windows {

// Pattern settings are structural: ordinary undoable, multi-edit and reset
// controls without keyframe buttons (owner decision 2026-10-11).
void ObjectTypePropertiesPanel::setup_pattern_controls(QWidget* parent, QVBoxLayout* layout) {
  const core::PatternIntent defaults;
  const auto number = [&](QBoxLayout* row, const core::PatternNumber& spec) {
    add_number(row, QString::fromUtf8(spec.label.data(), spec.label.size()), spec.property,
               defaults.*spec.member, spec.low, spec.step == 1);
    auto* field = fields_.back().control->editor();
    field->setRange(spec.low, spec.high);
    field->setDecimals(spec.step == 1 ? 0 : 2);
    field->setSingleStep(spec.step);
    field->setScrubStep(spec.step);
    field->setScrubModifierSteps(spec.step == 1 ? 1 : spec.step * .1, spec.step * 10);
  };
  const auto choice = [&](const char* id, const char* title, QStringList values, QStringList labels, int default_index) {
    auto* row = new QWidget(parent);
    auto* line = new QHBoxLayout(row); line->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel(QString::fromLatin1(title), row);
    auto* field = new QComboBox(row);
    for (qsizetype i = 0; i < values.size(); ++i) field->addItem(labels[i], values[i]);
    field->setObjectName(QStringLiteral("Object_") + id);
    field->setAccessibleName(label->text()); field->setPlaceholderText(QStringLiteral("—"));
    initialize_property(field, default_index); label->setBuddy(field);
    line->addWidget(label); line->addWidget(field, 1); layout->addWidget(row);
    perspective_choices_.push_back({id, field, nullptr, false});
    connect(field, &QComboBox::activated, this, [this, field, property = std::string(id)](int index) {
      if (refreshing_ || index < 0) return;
      const auto result = editor_.properties.set_properties(
          {{property, core::PropertyValue{field->currentData().toString().toStdString()}}}, "Edit Pattern");
      if (!result.ok) failed_(QString::fromStdString(result.message)); else changed_();
    });
  };
  const auto* width = core::pattern_number("pattern.width");
  if (!width || !supports(width->property)) return;
  auto* size = new QHBoxLayout; size->setSpacing(5); layout->addLayout(size);
  number(size, *width);
  number(size, *core::pattern_number("pattern.height"));
  choice("pattern.quality", "Quality", {"1x", "2x", "3x", "4x"}, {"1×", "2×", "3×", "4×"}, 0);
  choice("pattern.lattice", "Lattice", {"grid", "brick", "half-drop"}, {"Grid", "Brick", "Half-drop"}, 0);
  number(layout, *core::pattern_number("pattern.offset"));
  choice("pattern.output", "Output", {"fill-artboard", "columns-rows", "single-tile", "hidden"},
         {"Fill Artboard", "Columns × Rows", "Single Tile", "Hidden"}, 0);
  auto* count = new QHBoxLayout; count->setSpacing(5); layout->addLayout(count);
  number(count, *core::pattern_number("pattern.columns"));
  number(count, *core::pattern_number("pattern.rows"));
}

}  // namespace vecto::ui::windows
