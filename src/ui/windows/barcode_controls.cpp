#include "barcode_controls.hpp"
#include "barcode_segments_controls.hpp"

#include "animation_key_button.hpp"
#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "component_animation_controls.hpp"
#include "compact_appearance_color_control.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "property_layout.hpp"
#include "qr_payload_field.hpp"
#include "grouped_combo_box.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/barcode_options.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>

namespace vecto::ui::windows {
namespace {
QString qtext(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

bool per_type_option(std::string_view id) {
  return id == "primitive.barcode.encoding_mode" || id == "primitive.barcode.symbol_version" ||
      id == "primitive.barcode.mask" || id == "primitive.barcode.rows";
}
}

BarcodeControls::BarcodeControls(core::EditorServices& editor, std::function<void()> changed,
                                 std::function<void(QString)> failed, NumberAdder add_number, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      color_edit_(editor_, failed_, [this](const core::ActionResult& result) {
        if (retiring_) {
          return;
        }
        if (!result.ok) {
          failed_(QString::fromStdString(result.message));
        }
        changed_();
      }) {
  setObjectName(QStringLiteral("barcodeControls"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  layout->setAlignment(Qt::AlignTop);
  constexpr std::array groups{"Content", "Symbology", "Dimensions", "Text", "Appearance", "Encoding", "Structured Append"};
  const core::BarcodeIntent defaults;
  for (const auto* group : groups) {
    auto* heading = new AttributeGroupTitle(QString::fromUtf8(group), this);
    layout->addWidget(heading);
    const auto first = fields_.size();
    for (const auto& spec : core::barcode_properties()) {
      if (spec.group != group) {
        continue;
      }
      const auto id = std::string(spec.id);
      const auto initial = spec.read(defaults);
      const auto submit = [this, id](core::PropertyValue value) {
        if (refreshing_) {
          return;
        }
        const auto result = editor_.properties.set_properties({{id, std::move(value)}}, "Edit Barcode");
        if (!result.ok) {
          failed_(QString::fromStdString(result.message));
        } else {
          changed_();
        }
      };
      if (std::holds_alternative<double>(initial) && spec.choices.empty() && id != "primitive.barcode.symbology") {
        auto* number = add_number(layout, spec);
        bind_attribute_help(number, qtext(spec.id));
        bind_attribute_help(number->editor(), qtext(spec.id));
        Field field{id, number, nullptr, nullptr, {}};
        // Options with named per-symbology values show them in a list; quantities
        // such as DotCode columns keep the numeric field with the type's range.
        if (per_type_option(id)) {
          field.choice_row = new QWidget(this);
          auto* column = new QVBoxLayout(field.choice_row);
          column->setContentsMargins(0, 0, 0, 0);
          column->setSpacing(3);
          field.choice_label = new QLabel(qtext(spec.label), field.choice_row);
          column->addWidget(field.choice_label);
          field.choices = new QComboBox(field.choice_row);
          field.choices->setObjectName(QStringLiteral("BarcodeChoices_") + qtext(spec.id));
          field.choices->setAccessibleName(qtext(spec.label));
          field.choices->setPlaceholderText(QStringLiteral("—"));
          field.choice_label->setBuddy(field.choices);
          column->addWidget(field.choices);
          field.choice_animation = authored_property_key(editor_, id, changed_, failed_,
              field.choices, field.choices, true);
          bind_attribute_help(field.choices, qtext(spec.id));
          auto* choices = field.choices;
          connect(choices, &QComboBox::currentIndexChanged, this, [submit, choices](int index) {
            if (index >= 0) {
              submit(static_cast<double>(choices->itemData(index).toInt()));
            }
          });
          layout->addWidget(field.choice_row);
          field.choice_row->hide();
        }
        fields_.push_back(std::move(field));
        continue;
      }
      auto* row = new QWidget(this);
      auto* column = new QVBoxLayout(row);
      column->setContentsMargins(0, 0, 0, 0);
      column->setSpacing(3);
      layout->addWidget(row);
      auto* label = new QLabel(qtext(spec.label), row);
      column->addWidget(label);
      if (id == "primitive.barcode.segments") {
        auto* field = new BarcodeSegmentsControls(editor_, changed_, failed_, row);
        column->addWidget(field);
        fields_.push_back({id, row, label, nullptr, [field](const core::PropertyDescriptor& value) {
          field->refresh(value);
        }});
      } else if (std::holds_alternative<core::Color>(initial)) {
        background_ = new CompactAppearanceColorControl(qtext(spec.label), false, {
            [this] { return !retiring_ && color_edit_.begin("Barcode Background"); },
            [this, id](core::Color color) {
              if (!retiring_ && color_edit_ &&
                  color_edit_.check(editor_.properties.stream_properties({{id, color}}))) {
                changed_();
              }
            },
            [this] { if (!retiring_) color_edit_.commit(); },
            [this] { if (!retiring_) color_edit_.cancel(); }, {}, {}}, row,
            std::get<core::Color>(initial));
        background_->setObjectName(QStringLiteral("Object_") + qtext(spec.id));
        background_->setStableSamplingSource(true);
        background_->configureAnimation(editor_, [this, id] {
          std::vector<core::AnimationPropertyAddress> addresses;
          for (const auto& owner : editor_.properties.animation_property_targets(id)) {
            addresses.push_back({owner, id});
          }
          return addresses;
        }, changed_, failed_);
        background_->setSamplePreview([this, id](core::Color color) {
          if (retiring_ || !color_edit_) {
            return;
          }
          std::vector<core::TargetPropertyEdits> edits;
          const auto& document = editor_.session.displayed_document();
          for (const auto& owner : editor_.properties.animation_property_targets(id)) {
            if (const auto* primitive = document.find_primitive(owner)) {
              auto sampled = color;
              sampled.alpha = primitive->barcode.read().background.alpha;
              edits.push_back({owner, {{id, sampled}}});
            }
          }
          if (color_edit_.check(editor_.properties.stream_target_properties(edits))) {
            changed_();
          }
        });
        bind_attribute_help(background_, qtext(spec.id));
        column->addWidget(background_);
        fields_.push_back({id, row, label, nullptr, [this](const core::PropertyDescriptor& value) {
          background_->setMixedColor(value.mixed);
          if (value.common_value) {
            background_->setColor(std::get<core::Color>(*value.common_value));
          }
        }});
      } else if (std::holds_alternative<std::string>(initial) && id != "primitive.barcode.content") {
        // Primary Message and Sequence ID are single-line values; Enter commits.
        auto* field = new QrPayloadField<QLineEdit>(row);
        field->setObjectName(QStringLiteral("Object_") + qtext(spec.id));
        field->setAccessibleName(qtext(spec.label));
        label->setBuddy(field);
        field->submitted = [submit](std::string value) { submit(std::move(value)); };
        bind_property_default(field, std::get<std::string>(initial),
            [submit](const std::string& value) { submit(value); });
        auto* key = authored_property_key(editor_, id, changed_, failed_, field, field, true);
        key->setBeforeCommand([field] { field->commit(); });
        bind_attribute_help(field, qtext(spec.id));
        column->addWidget(field);
        fields_.push_back({id, row, label, key, [this, field](const core::PropertyDescriptor& value) {
          field->refresh(value.mixed ? QString{} : QString::fromStdString(std::get<std::string>(*value.common_value)),
              value.mixed, InspectorRefresh::preserve_pending_input(field, editor_));
        }});
      } else if (std::holds_alternative<std::string>(initial)) {
        auto* field = new QrPayloadField<QPlainTextEdit>(row);
        field->setFixedHeight(82);
        field->setObjectName(QStringLiteral("Object_") + qtext(spec.id));
        field->setAccessibleName(qtext(spec.label));
        label->setBuddy(field);
        field->submitted = [submit](std::string value) { submit(std::move(value)); };
        bind_property_default(field, std::get<std::string>(initial),
            [submit](const std::string& value) { submit(value); });
        auto* key = authored_property_key(editor_, id, changed_, failed_, field, field, true);
        key->setBeforeCommand([field] { field->commit(); });
        bind_attribute_help(field, qtext(spec.id));
        column->addWidget(field);
        diagnostic_ = new QLabel(row);
        diagnostic_->setObjectName(QStringLiteral("BarcodeDiagnostic"));
        diagnostic_->setTextFormat(Qt::PlainText);
        diagnostic_->setWordWrap(true);
        diagnostic_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        bind_attribute_help(diagnostic_, QStringLiteral("barcode.diagnostic"));
        column->addWidget(diagnostic_);
        content_help_ = new QLabel(row);
        content_help_->setObjectName(QStringLiteral("BarcodeContentGuidance"));
        content_help_->setTextFormat(Qt::PlainText);
        content_help_->setWordWrap(true);
        content_help_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        column->addWidget(content_help_);
        use_example_ = new QPushButton(QStringLiteral("Use Example"), row);
        use_example_->setObjectName(QStringLiteral("BarcodeUseExample"));
        bind_attribute_help(use_example_, QStringLiteral("barcode.use_example"));
        connect(use_example_, &QPushButton::clicked, this, [this, field] {
          field->commit();
          use_example();
        });
        column->addWidget(use_example_, 0, Qt::AlignLeft);
        fields_.push_back({id, row, label, key, [this, field](const core::PropertyDescriptor& value) {
          field->refresh(value.mixed ? QString{} : QString::fromStdString(std::get<std::string>(*value.common_value)),
              value.mixed, InspectorRefresh::preserve_pending_input(field, editor_));
        }});
      } else if (std::holds_alternative<bool>(initial)) {
        label->hide();
        auto* field = new MixedStateCheckBox(qtext(spec.label), row);
        field->setObjectName(QStringLiteral("Object_") + qtext(spec.id));
        initialize_property(field, std::get<bool>(initial));
        column->addWidget(field);
        auto* key = authored_property_key(editor_, id, changed_, failed_, field, field, true);
        bind_attribute_help(field, qtext(spec.id));
        connect(field, &QCheckBox::checkStateChanged, this, [submit](Qt::CheckState value) {
          if (value != Qt::PartiallyChecked) {
            submit(value == Qt::Checked);
          }
        });
        fields_.push_back({id, row, nullptr, key, [field](const core::PropertyDescriptor& value) {
          const QSignalBlocker blocker(field);
          field->setCheckState(value.mixed ? Qt::PartiallyChecked
              : std::get<bool>(*value.common_value) ? Qt::Checked : Qt::Unchecked);
        }});
      } else {
        QComboBox* field = nullptr;
        if (id == "primitive.barcode.symbology") {
          auto* grouped = new GroupedComboBox(row);
          grouped->setMenuSearch(QStringLiteral("BarcodeSymbologySearch"), QStringLiteral("Search barcode types"),
              QStringLiteral("Search barcode types"), QStringLiteral("barcode.symbology_search"));
          field = grouped;
        } else {
          field = new QComboBox(row);
        }
        field->setObjectName(QStringLiteral("Object_") + qtext(spec.id));
        field->setAccessibleName(qtext(spec.label));
        label->setBuddy(field);
        if (id == "primitive.barcode.symbology") {
          for (const auto& type : core::barcode_symbologies()) {
            field->addItem(qtext(type.label), type.id);
            const int index = field->count() - 1;
            field->setItemData(index, QStringList{qtext(type.category)}, GroupedComboBox::group_role);
            field->setItemData(index, qtext(type.format), Qt::ToolTipRole);
            // Search also matches the standard's catalog name, e.g. "EAN13" or "PDF417".
            field->setItemData(index, qtext(type.label) + QStringLiteral(" · ") + qtext(type.name),
                GroupedComboBox::search_text_role);
          }
        } else {
          int index = 0;
          for (const auto& name : qtext(spec.choices).split('|')) {
            field->addItem(name, index++);
          }
        }
        field->setPlaceholderText(QStringLiteral("—"));
        initialize_property(field, field->findData(static_cast<int>(std::get<double>(initial))));
        column->addWidget(field);
        auto* key = authored_property_key(editor_, id, changed_, failed_, field, field, true);
        bind_attribute_help(field, qtext(spec.id));
        connect(field, &QComboBox::currentIndexChanged, this, [submit, field](int index) {
          if (index >= 0) {
            submit(static_cast<double>(field->itemData(index).toInt()));
          }
        });
        fields_.push_back({id, row, label, key, [field](const core::PropertyDescriptor& value) {
          const QSignalBlocker blocker(field);
          field->setCurrentIndex(value.mixed ? -1 : field->findData(static_cast<int>(std::get<double>(*value.common_value))));
        }});
      }
    }
    sections_.push_back({heading, first, fields_.size()});
  }
  const auto row = [&](std::string_view id) -> QWidget* {
    const auto found = std::ranges::find(fields_, id, &Field::id);
    return found == fields_.end() ? nullptr : found->row;
  };
  for (const auto& ids : {std::pair{"primitive.barcode.whitespace_width", "primitive.barcode.whitespace_height"},
                        std::pair{"primitive.barcode.module_size", "primitive.barcode.height"},
                        std::pair{"primitive.barcode.append_count", "primitive.barcode.append_index"},
                        std::pair{"primitive.barcode.small_text", "primitive.barcode.bold_text"}}) {
    pair_property_rows(layout, row(ids.first), row(ids.second));
  }
}

BarcodeControls::~BarcodeControls() {
  retiring_ = true;
  color_edit_.cancel({});
  if (background_) {
    background_->cancelEditing();
  }
}

std::size_t BarcodeControls::refresh(const std::vector<core::PropertyDescriptor>& descriptors) {
  refreshing_ = true;
  if (!refresh_.update(editor_, descriptors, {}, true, true)) {
    for (auto& field : fields_) {
      if (field.update) {
        refresh_.bind(field.id, [this, field = &field] {
          if (const auto* value = refresh_.property(field->id); value && value->common_value) {
            field->update(*value);
          } else if (value && value->mixed) {
            field->update(*value);
          }
        });
      }
    }
  }
  std::vector<const core::PrimitiveIntent*> barcodes;
  for (const auto& id : editor_.session.inspected_selection().ordered) {
    const auto* primitive = editor_.session.displayed_document().find_primitive(id);
    if (primitive && primitive->kind == core::PrimitiveKind::barcode) {
      barcodes.push_back(primitive);
    }
  }
  const core::BarcodeSymbology* type = nullptr;
  bool mixed = false;
  for (const auto* primitive : barcodes) {
    const auto* candidate = core::barcode_symbology(primitive->barcode.read().symbology);
    mixed = mixed || (type && candidate != type);
    type = candidate;
  }
  // Valid only during this refresh; the displayed document may be replaced later.
  const core::BarcodeIntent* shared = !mixed && !barcodes.empty() ? &barcodes.front()->barcode.read() : nullptr;
  if (content_help_) {
    QString help;
    if (mixed) {
      help = QStringLiteral("Multiple barcode types selected. Select one type to see its content format and example.");
    } else if (type) {
      help = qtext(type->format) + QStringLiteral("\nExample: ") + qtext(type->example);
      if (!type->example_primary.empty()) {
        help += QStringLiteral("\nPrimary Message: ") + qtext(type->example_primary);
      }
    }
    content_help_->setText(help);
    // The encoder's own message explains a missing or rejected symbol inline.
    std::size_t reporting = 0;
    QString first;
    for (const auto* primitive : barcodes) {
      const auto detail = core::barcode_diagnostic(primitive->barcode.read());
      if (!detail.empty()) {
        if (first.isEmpty()) {
          first = QString::fromStdString(detail);
        }
        ++reporting;
      }
    }
    if (reporting > 1 || (reporting == 1 && barcodes.size() > 1)) {
      first = QStringLiteral("%1 of %2 selected barcodes report: ").arg(reporting).arg(barcodes.size()) + first;
    }
    diagnostic_->setText(first);
    diagnostic_->setVisible(reporting > 0);
    const bool example_differs = type && !mixed && std::ranges::any_of(barcodes, [&](const auto* primitive) {
      const auto& intent = primitive->barcode.read();
      return intent.content != type->example ||
          (!type->example_primary.empty() && intent.primary != type->example_primary);
    });
    use_example_->setVisible(example_differs);
  }
  std::size_t visible = 0;
  for (auto& field : fields_) {
    const auto found = std::ranges::find(descriptors, field.id, &core::PropertyDescriptor::id);
    bool available = found != descriptors.end();
    bool applicable = false;
    for (const auto* primitive : barcodes) {
      if (core::barcode_property_visible(field.id, primitive->barcode.read())) {
        applicable = true;
        break;
      }
    }
    available = available && applicable;
    if (field.choices) {
      refresh_choices(field, descriptors, available, shared);
    }
    field.row->setVisible(available && !field.showing_choices);
    if (!available) {
      continue;
    }
    // The object panel counts the numeric fields it owns; count only rows built here.
    if (field.update || field.showing_choices) {
      ++visible;
    }
    field.row->setEnabled(found->eligible != 0);
    if (field.label) {
      field.label->setText(QString::fromStdString(found->label));
    }
    if (field.animation) {
      field.animation->refresh();
    }
  }
  for (const auto& section : sections_) {
    const bool shown = std::any_of(fields_.begin() + static_cast<std::ptrdiff_t>(section.first),
        fields_.begin() + static_cast<std::ptrdiff_t>(section.end),
        [](const auto& field) {
          return !field.row->isHidden() || (field.choice_row && !field.choice_row->isHidden());
        });
    section.title->setVisible(shown);
  }
  refreshing_ = false;
  return visible;
}

bool BarcodeControls::shows_number(std::string_view id) const {
  const auto found = std::ranges::find(fields_, id, &Field::id);
  return found == fields_.end() || !found->showing_choices;
}

void BarcodeControls::refresh_choices(Field& field, const std::vector<core::PropertyDescriptor>& descriptors,
                                      bool available, const core::BarcodeIntent* shared) {
  // Named values need one shared symbology; a mixed selection edits the raw number.
  const auto values = shared ? core::barcode_option_values(field.id, *shared) : std::nullopt;
  field.showing_choices = available && values && !values->choices.empty();
  field.choice_row->setVisible(field.showing_choices);
  if (!field.showing_choices) {
    return;
  }
  const QSignalBlocker blocker(field.choices);
  if (field.choice_symbology != shared->symbology) {
    field.choices->clear();
    for (const auto& choice : values->choices) {
      field.choices->addItem(QString::fromStdString(choice.label), choice.value);
    }
    field.choice_symbology = shared->symbology;
  }
  const auto found = std::ranges::find(descriptors, field.id, &core::PropertyDescriptor::id);
  field.choice_row->setEnabled(found->eligible != 0);
  field.choice_label->setText(QString::fromStdString(found->label));
  int index = -1;
  if (!found->mixed && found->common_value) {
    index = field.choices->findData(static_cast<int>(std::get<double>(*found->common_value)));
  }
  field.choices->setCurrentIndex(index);
  if (field.choice_animation) {
    field.choice_animation->refresh();
  }
}

void BarcodeControls::use_example() {
  const core::BarcodeSymbology* type = nullptr;
  const auto& document = editor_.session.displayed_document();
  for (const auto& id : editor_.session.inspected_selection().ordered) {
    const auto* primitive = document.find_primitive(id);
    if (!primitive || primitive->kind != core::PrimitiveKind::barcode) {
      continue;
    }
    const auto* candidate = core::barcode_symbology(primitive->barcode.read().symbology);
    if (type && candidate != type) {
      return;
    }
    type = candidate;
  }
  if (!type) {
    return;
  }
  std::vector<core::PropertyEdit> edits{
      {"primitive.barcode.content", std::string(type->example)}};
  if (!type->example_primary.empty()) {
    edits.push_back({"primitive.barcode.primary", std::string(type->example_primary)});
  }
  const auto result = editor_.properties.set_properties(edits, "Use Barcode Example");
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
  }
  changed_();
}

}  // namespace vecto::ui::windows
