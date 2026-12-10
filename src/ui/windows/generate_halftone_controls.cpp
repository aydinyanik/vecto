#include "generate_controls.hpp"

#include "attribute_tooltips.hpp"
#include "font_family_popup.hpp"
#include "object_field_controls.hpp"
#include "typography_dropdown.hpp"

#include <QtCore/QSet>
#include <QtCore/QSignalBlocker>
#include <QtGui/QFontDatabase>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QToolButton>

#include <utility>

namespace vecto::ui::windows {
namespace {
const std::string* descriptor_text(const core::PropertyDescriptor* descriptor) {
  if (!descriptor || descriptor->mixed || !descriptor->common_value) return nullptr;
  return std::get_if<std::string>(&*descriptor->common_value);
}

bool glyph_only(std::string_view id) {
  return id == "halftone.order" || id == "halftone.fit" || id == "halftone.cycle" ||
      id == "halftone.cycle_rate" || id == "halftone.seed";
}

bool character_only(std::string_view id) {
  return id == "halftone.characters" || id == "halftone.font_family" || id == "halftone.font_style";
}
}  // namespace

bool GenerateControls::add_halftone_control(const core::PropertyDescriptor& descriptor) {
  if (!character_only(descriptor.id)) return false;
  const auto label = QString::fromStdString(descriptor.label);
  const auto name = QStringLiteral("Generate_") + QString::fromStdString(descriptor.id);
  const auto commit = [this, id = descriptor.id](const QString& value) {
    finish(editor_.properties.set_properties({{id, value.toStdString()}}, "Edit Generate Attribute"));
  };
  QWidget* field = nullptr;
  // The widget placed in the form when the field shares its row.
  QWidget* placed = nullptr;
  if (descriptor.id == "halftone.characters") {
    auto* line = new QLineEdit(body_);
    line->setAccessibleName(label);
    refresh_.bind(descriptor.id, [this, line, id = descriptor.id] {
      if (InspectorRefresh::preserve_pending_input(line, editor_)) return;
      const auto* property = refresh_.property(id);
      const auto* value = descriptor_text(property);
      const QSignalBlocker blocker(line);
      line->setText(value ? QString::fromStdString(*value) : QString{});
      line->setPlaceholderText(property && property->mixed ? QString::fromUtf8("—") : QString{});
    });
    QObject::connect(line, &QLineEdit::editingFinished, line, [line, commit] {
      if (!line->isModified()) return;
      line->setModified(false);
      commit(line->text());
    });
    field = line;
  } else if (descriptor.id == "halftone.font_family") {
    // The Text tool's font family picker; the family commits when chosen.
    auto* button = new TypographyFamilyButton(false, body_);
    button->setAccessibleName(label);
    auto* popup = new FontFamilyPopup(button);
    popup->preview = [](const QString&) {};
    popup->cancel = [] {};
    popup->commit = [commit](const QString& family) {
      commit(family);
      return true;
    };
    QObject::connect(button, &QToolButton::clicked, button, [this, button, popup] {
      QSet<QString> used;
      for (const auto& text : editor_.session.document().texts())
        used.insert(QString::fromStdString(text.font.family));
      popup->open(*button, QFontDatabase::families(), std::move(used), button->text());
    });
    refresh_.bind(descriptor.id, [this, button, id = descriptor.id] {
      const auto* value = descriptor_text(refresh_.property(id));
      button->setText(value ? QString::fromStdString(*value) : QString::fromUtf8("—"));
      button->setProperty("vectoMixed", !value);
    });
    field = button;
    // Weight and Italic (the Font Style property) join this row.
    placed = new QWidget(body_);
    halftone_font_fields_ = new QHBoxLayout(placed);
    halftone_font_fields_->setContentsMargins(0, 0, 0, 0);
    halftone_font_fields_->setSpacing(5);
    // Family, weight and Italic pack against the right edge.
    halftone_font_fields_->addStretch(1);
    halftone_font_fields_->addWidget(button);
  } else {
    add_halftone_font_switches(descriptor, commit);
    return true;
  }
  field->setObjectName(name);
  if (const auto fallback = generate_default_value(descriptor.id, selected_kind(), false))
    bind_property_reset(field, [this, id = descriptor.id, initial = *fallback] {
      finish(editor_.properties.set_properties({{id, initial}}, "Reset Generate Attribute"));
    });
  decorate(field, descriptor);
  auto* row = rows_.label(label, field, descriptor);
  form_->addRow(row, placed ? placed : field);
  return true;
}

// The weight list and I beside the Font Family button. They write the Font Style
// text (such as "Black" or "Light Italic") and keep its own key control.
void GenerateControls::add_halftone_font_switches(const core::PropertyDescriptor& descriptor,
                                                  const std::function<void(const QString&)>& commit) {
  auto* layout = std::exchange(halftone_font_fields_, nullptr);
  if (!layout) return;
  const auto prepare = [&](QWidget* field, const QString& accessible) {
    field->setAccessibleName(accessible);
    field->setObjectName(QStringLiteral("Generate_") + QString::fromStdString(descriptor.id));
    field->setToolTip(attribute_tooltip(QString::fromStdString(descriptor.id)));
    field->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    if (const auto fallback = generate_default_value(descriptor.id, selected_kind(), false))
      bind_property_reset(field, [this, id = descriptor.id, initial = *fallback] {
        finish(editor_.properties.set_properties({{id, initial}}, "Reset Generate Attribute"));
      });
  };
  auto* weight = new TypographyComboBox({}, body_);
  weight->setPlaceholderText(QString::fromUtf8("—"));
  for (const auto& entry : core::kHalftoneFontWeights)
    weight->addItem(QString::fromUtf8(entry.name.data(), qsizetype(entry.name.size())), entry.weight);
  prepare(weight, QStringLiteral("Font Weight"));

  auto* italic = new QToolButton(body_);
  italic->setText(QStringLiteral("I"));
  italic->setCheckable(true);
  auto slanted = italic->font();
  slanted.setItalic(true);
  italic->setFont(slanted);
  prepare(italic, QStringLiteral("Italic"));

  refresh_.bind(descriptor.id, [this, weight, italic, id = descriptor.id] {
    const auto* style = descriptor_text(refresh_.property(id));
    const QSignalBlocker weight_blocker(weight);
    const QSignalBlocker italic_blocker(italic);
    weight->setCurrentIndex(style ? weight->findData(core::halftone_font_style_weight(*style)) : -1);
    italic->setChecked(style && core::halftone_font_style_italic(*style));
    weight->setProperty("vectoMixed", !style);
    italic->setProperty("vectoMixed", !style);
  });
  const auto chosen = [weight, italic, commit] {
    const int index = weight->currentIndex();
    const int value = index < 0 ? 400 : weight->itemData(index).toInt();
    commit(QString::fromStdString(core::halftone_font_style_name(value, italic->isChecked())));
  };
  QObject::connect(weight, &QComboBox::activated, weight, chosen);
  QObject::connect(italic, &QToolButton::clicked, italic, chosen);
  // The key control of Font Style, without a second caption.
  layout->addWidget(rows_.label(QString{}, weight, descriptor));
  layout->addWidget(weight);
  layout->addWidget(italic);
}

void GenerateControls::add_halftone_shapes() {
  ObjectListSpec list;
  list.prefix = core::kHalftoneShapesPrefix;
  list.list_name = QStringLiteral("Generate_halftone.shapes");
  list.entry_name = QStringLiteral("HalftoneShapeSetObject");
  list.add_name = QStringLiteral("HalftoneShapeSetAdd");
  list.select_name = QStringLiteral("HalftoneShapeSetSelectObjects");
  list.label = "Shape Set";
  list.accessible = "Halftone Shape Set objects";
  list.noun = "Shape Set Object";
  list.help = QStringLiteral("halftone.shapes");
  list.list = [](const core::Document& document, const core::Uuid& target) -> const std::vector<core::Uuid>* {
    const auto* generator = document.find_generate_modifier(target);
    return generator && generator->kind == core::GenerateModifierKind::halftone ? &generator->halftone.shapes : nullptr;
  };
  add_object_list(*form_, editor_, list, changed_, failed_, &refresh_);
}

void GenerateControls::refresh_halftone_visibility(const std::vector<core::PropertyDescriptor>& descriptors) {
  const auto shape = std::ranges::find(descriptors, "halftone.shape", &core::PropertyDescriptor::id);
  if (shape == descriptors.end()) return;
  // A mixed selection shows every row that applies to one of its Shapes.
  const auto* value = descriptor_text(&*shape);
  const auto parsed = value ? core::halftone_choice<core::HalftoneShape>(*value, core::kHalftoneShapes) : std::nullopt;
  const auto uses = [&](core::HalftoneShape wanted) { return !parsed || *parsed == wanted; };
  const bool glyphs = !parsed || core::halftone_uses_glyphs(*parsed);
  apply_row_visibility([&](std::string_view id) -> std::optional<bool> {
    if (id == kGenerateHalftoneShapesSlot) return uses(core::HalftoneShape::shape_set);
    if (character_only(id)) return uses(core::HalftoneShape::characters);
    if (glyph_only(id)) return glyphs;
    return std::nullopt;
  });
}

std::vector<std::string> GenerateControls::halftone_structure() const {
  std::vector<std::string> structure;
  for (const auto& id : editor_.session.inspected_selection().ordered) {
    const auto* generator = editor_.session.document().find_generate_modifier(id);
    if (!generator || generator->kind != core::GenerateModifierKind::halftone) continue;
    // Only the Shape Set entries shape the rows; selecting another Halftone keeps them.
    for (const auto& shape : generator->halftone.shapes) structure.push_back(shape.text());
  }
  return structure;
}

}  // namespace vecto::ui::windows
