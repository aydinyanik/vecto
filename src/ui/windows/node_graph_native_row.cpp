#include "vecto/core/graph_shader.hpp"
#include "node_graph_native_row.hpp"
#include "node_graph_fx_rows.hpp"
#include "node_graph_socket_rows.hpp"
#include "node_graph_card_schema.hpp"
#include "node_graph_noise_rows.hpp"
#include "attribute_tooltips.hpp"
#include "effector_field_creation_catalog.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/node_graph_lists.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/property_definitions.hpp"
#include "node_graph_node_addresses.hpp"
#include <QtGui/QKeyEvent>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {
void NodeGraphNativeRow::showStructure(const core::PropertyGraphNode& node) {
  const auto value = node_graph_structure_value(node, spec_.id);
  if (!value) return;
  if (combo_) {
    const QSignalBlocker block(combo_);
    combo_->setCurrentIndex(int(std::get<std::int64_t>(*value)));
  } else if (boolean_) {
    const QSignalBlocker block(boolean_);
    boolean_->setChecked(std::get<bool>(*value));
  } else if (const auto* text = std::get_if<std::string>(&*value); text && text_ && !text_->hasFocus()) {
    const QSignalBlocker block(text_);
    text_->setText(QString::fromStdString(*text));
  }
}
void NodeGraphNativeRow::refreshLabel(const core::PropertyGraphNode& node) {
  if (schema_changed_) { showStructure(node); return; }
  const auto accessible = QString::fromUtf8(core::graph_is_native(node.kind) ? core::graph_native_type(node)->label.data() : core::graph_family_label(node.kind).data()) + " · " + QString::fromStdString(node_graph_card_field_label(node, spec_));
  if (field_->accessibleName() != accessible) field_->setAccessibleName(accessible);
  if (!core::graph_is_native(node.kind) && core::graph_storage_input_count(node.kind) &&
      (spec_.id.starts_with("input.") || spec_.id.starts_with("boolean.") || spec_.id.starts_with("string."))) {
    const auto previous_label = spec_.label; const auto previous_initial = spec_.initial;
    update_node_graph_card_field_spec(node, spec_, std::size_t(spec_.id.back() - '0'));
    if (number_ && previous_initial != spec_.initial) number_->setDefaultValue(std::holds_alternative<double>(spec_.initial) ? std::get<double>(spec_.initial) : double(std::get<std::int64_t>(spec_.initial)));
    if (spec_.label != previous_label) {
      if (number_) number_->setFieldLabel(QString::fromStdString(spec_.label));
      if (boolean_) boolean_->setText(QString::fromStdString(spec_.label));
      if (auto* caption = findChild<QLabel*>(QString{}, Qt::FindDirectChildrenOnly)) caption->setText(QString::fromStdString(spec_.label));
      field_->setAccessibleName(QString::fromUtf8(core::graph_family_label(node.kind).data()) + " · " + QString::fromStdString(spec_.label));
    }
  }
  const auto label = native_property_label(node, spec_);
  if (label == spec_.label) return;
  spec_.label = label;
  if (number_) number_->setFieldLabel(QString::fromStdString(label));
  if (const auto type = core::graph_native_type(node))
    field_->setAccessibleName(QString::fromUtf8(type->label.data(), int(type->label.size())) + " · " + QString::fromStdString(label));
}
QString native_input_label(const core::PropertyGraphNode& node, std::size_t port) {
  const auto kind = node.kind;
  if (kind == core::PropertyGraphNodeKind::modifier) return QString::fromStdString(core::graph_modifier_input_label(node, port));
  if (core::graph_is_particle(kind)) return QString::fromUtf8(core::graph_particle_input_label(kind, port).data());
  if (core::graph_is_shader(kind)) {
    const auto label = core::graph_shader_input_label(node, port);
    return QString::fromUtf8(label.data(), qsizetype(label.size()));
  }
  if (kind == core::PropertyGraphNodeKind::field) return "Field Data";
  if (kind == core::PropertyGraphNodeKind::effector_list) return "Field";
  if ((kind == core::PropertyGraphNodeKind::cloner || kind == core::PropertyGraphNodeKind::automata) && port == 1) return "Effectors";
  if (const auto* socket = core::graph_set_appearance_socket(kind, port))
    return QString::fromUtf8(socket->label.data(), static_cast<qsizetype>(socket->label.size()));
  if (kind == core::PropertyGraphNodeKind::blend_geometry) return port == 0 ? "Source A" : "Source B";
  if (kind == core::PropertyGraphNodeKind::cloner || kind == core::PropertyGraphNodeKind::automata || kind == core::PropertyGraphNodeKind::symmetry) return "Source";
  return core::graph_geometry_input_count(kind) == 1 ? "Geometry" : port == 0 ? "A" : "B";
}
std::string native_property_label(const core::PropertyGraphNode& node, const core::NativeGraphProperty& spec) {
  if (node.kind == core::PropertyGraphNodeKind::bounds && spec.id == core::kGraphBoundsTop)
    return std::get<bool>(node.native_values[core::graph_native_property_index(node, core::kGraphBoundsLinkedMargins)]) ? "Margin" : "Top";
  if (node.kind == core::PropertyGraphNodeKind::field && spec.id == core::kFieldSizeX) {
    // Linear and Radial Fields have one size, named as in the Field's inspector.
    const auto at = core::graph_native_property_index(node, core::kFieldKind);
    const auto* kind = at < node.native_values.size() ? std::get_if<std::string>(&node.native_values[at]) : nullptr;
    if (kind && *kind == core::field_kind_name(core::FieldKind::linear)) return "Width";
    if (kind && *kind == core::field_kind_name(core::FieldKind::radial)) return "Diameter";
  }
  return spec.label;
}
QHBoxLayout* node_graph_row_layout(QWidget& owner) {
  auto* layout = new QHBoxLayout(&owner); layout->setContentsMargins(0, 0, 0, 0);
  owner.setMinimumHeight(30); return layout;
}
bool node_graph_field_reference(core::PropertyGraphNodeKind kind, std::string_view id) {
  if (core::graph_is_list(kind)) {
    const auto parts = core::graph_list_item_setting_parts(id);
    return parts && core::graph_list_reference_setting(parts->second);
  }
  return kind == core::PropertyGraphNodeKind::field &&
      (id == core::kFieldImageReference || id == core::kFieldPathReference || id == core::kFieldPointReference);
}
void add_node_graph_row_field(QHBoxLayout& layout, QWidget& field, QLabel* caption) {
  if (caption) { caption->setBuddy(&field); layout.addWidget(caption); }
  layout.addWidget(&field, 1);
}
QStringList native_choice_labels(const core::NativeGraphProperty& property) {
  if (!property.choice_labels.empty()) return QString::fromStdString(property.choice_labels).split('|');
  if (auto fx = node_graph_fx_choice_labels(property.id)) return *std::move(fx);
  if (auto noise = node_graph_noise_choice_labels(property.id)) return *std::move(noise);
  if (property.id == core::kBooleanMode) return {"Union", "Difference / Subtract", "Intersection", "Exclude", "Compound"};
  if (property.id == core::kBooleanCompoundWindingRule) return {"Non-Zero", "Even-Odd"};
  if (property.id == "enum") return {"Curves", "Points Only"};
  if (property.id == "direction") return {"Read", "Write"};
  if (property.id == core::kFieldKind) {
    auto labels = QString::fromStdString(property.choices).split('|');
    for (auto& label : labels) for (const auto& entry : kFieldCreationCatalog)
      if (const auto id = core::field_kind_name(entry.kind); label == QString::fromUtf8(id.data(), qsizetype(id.size()))) { label = QString::fromUtf8(entry.name); break; }
    return labels;
  }
  if (property.id == "mode") {
    auto labels = QString::fromStdString(property.choices).split('|');
    for (auto& label : labels) for (const auto& type : core::kGraphNodeTypes)
      if (label == QString::fromUtf8(type.id.data(), int(type.id.size()))) { label = QString::fromUtf8(core::graph_mode_label(type.kind).data()); break; }
    return labels;
  }
  auto labels = QString::fromStdString(property.choices).split('|');
  if (const auto* definition = core::find_property_definition(property.id))
    for (auto& label : labels) for (const auto& option : definition->options)
      if (label == QString::fromStdString(option.value) && !option.label.empty()) { label = QString::fromStdString(option.label); break; }
  return labels;
}
// The inspector's help text for the same property, else its readable name; never the internal id.
QString native_field_tooltip(const core::NativeGraphProperty& spec) {
  // An FX node's setting row (MAT-010b): the inspector's help for the same FX setting.
  if (node_graph_fx_card_row(spec.id)) return node_graph_fx_help(spec.id);
  // List item settings share the help of the native setting they author.
  const auto item = core::graph_list_item_setting_parts(spec.id);
  const std::string id = item ? std::string(item->second) : spec.id;
  const auto* definition = core::find_property_definition(id);
  if (definition && !definition->tooltip.empty()) return QString::fromStdString(std::string(definition->tooltip)) + "\nConnect a socket to override this default.";
  const auto help = attribute_tooltip(QString::fromStdString(id));
  // Source Look and Normalize are switches of the node, not socket defaults.
  if ((id == "source_look" || id == "noise_normalize") && !help.isEmpty()) return help;
  return (help.isEmpty() ? QString::fromStdString(spec.label) : help) + "\nConnect a socket to override this default.";
}
NodeGraphNativeRow::NodeGraphNativeRow(core::EditorServices& editor, const core::PropertyGraphNode& node,
    core::NativeGraphProperty spec, std::string_view type_label, Addresses addresses,
    std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent, std::function<void(int)> schema_changed)
  : QWidget(parent), editor_(editor), spec_(std::move(spec)), addresses_(std::move(addresses)),
    changed_(std::move(changed)), failed_(std::move(failed)), schema_changed_(std::move(schema_changed)) {
  setObjectName("nodeGraphPrimitiveRow");
  gesture_.set_targets([this] { return graph_edit_targets(editor_, addresses_(spec_.id)); });
  auto* line = node_graph_row_layout(*this);
  const auto label = QString::fromStdString(native_property_label(node, spec_));
  const auto edit = [this](const core::AnimationValue& value) { change(value); };
  if (node_graph_field_reference(node.kind, spec_.id)) {
    reference_ = make_object_reference_picker(editor_, this, {}, label,
        [edit](std::optional<core::Uuid> value) { edit(value ? value->text() : std::string{}); });
    reference_->setLabels(label, "None / inherited data", "Drop or pick a source", "Clear source");
    field_ = reference_;
  } else if (!spec_.choices.empty()) {
    auto* field = combo_ = new QComboBox(this);
    const auto choices = QString::fromStdString(spec_.choices).split('|');
    field->addItems(native_choice_labels(spec_)); field->setPlaceholderText("—");
    for (int i = 0; i < choices.size(); ++i) field->setItemData(i, choices[i]);
    connect(field, &QComboBox::activated, this, [edit, choices, initial = spec_.initial](int index) {
      if (index < 0) return;
      edit(std::holds_alternative<std::string>(initial) ? core::AnimationValue{choices[index].toStdString()} :
          std::holds_alternative<std::int64_t>(initial) ? core::AnimationValue{std::int64_t(index)} : core::AnimationValue{double(index)});
    });
    field_ = field;
  } else if (std::holds_alternative<double>(spec_.initial) || std::holds_alternative<std::int64_t>(spec_.initial)) {
    const bool integer = std::holds_alternative<std::int64_t>(spec_.initial);
    const double initial = integer ? double(std::get<std::int64_t>(spec_.initial)) : std::get<double>(spec_.initial);
    auto* numeric = ui::make_numeric_field(label, initial, {.minimum=spec_.minimum, .maximum=spec_.maximum,
        .decimals=integer ? 0 : node_graph_noise_reciprocal(spec_.id) ? 6 : node_graph_fx_decimals(spec_.id, 3), .step=spec_.step,
        .fine=integer ? 1 : spec_.step * .1, .keyboard_tracking=false, .suffix=node_graph_fx_suffix(spec_.id)}, this);
    auto* field = number_ = numeric->editor(); field_ = field;
    field->setCompactLayout(true); field->setDefaultValue(initial); line->addWidget(numeric);
    // Ordinary numeric sockets remain Number properties even when displayed as integral indices.
    const bool integer_property = integer && !(spec_.id.starts_with("input.") && !core::graph_is_native(node.kind));
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, field, edit, integer_property](double value) {
      if (refreshing_ || !begin(field)) return;
      edit(integer_property ? core::AnimationValue{std::int64_t(std::llround(value))} : core::AnimationValue{value});
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { finish(false); });
    field->setEditingCanceledCallback([this] { finish(true); });
  } else if (const auto* initial = std::get_if<bool>(&spec_.initial)) {
    auto* field = boolean_ = new MixedStateCheckBox(label, this, *initial); field_ = field;
    connect(field, &QCheckBox::clicked, this, [edit](bool value) { edit(value); });
  } else if (const auto* initial = std::get_if<std::string>(&spec_.initial)) {
    auto* field = text_ = new QLineEdit(QString::fromStdString(*initial), this); field_ = field;
    field->setMaxLength(core::kGraphStringLimit); field->installEventFilter(this);
    connect(field, &QLineEdit::editingFinished, this, [field, edit] {
      if (!field->isModified()) return;
      field->setModified(false); edit(field->text().toStdString());
    });
  } else if (const auto* initial = std::get_if<core::Color>(&spec_.initial)) {
    auto* field = color_ = new CompactAppearanceColorControl(QString::fromStdString(spec_.id), false,
        {[this] { return begin(this); }, [edit](core::Color value) { edit(value); },
         [this] { finish(false); }, [this] { finish(true); }, {}}, this);
    field->setDefaultValue(*initial); field_ = field;
    field->configureExposure(editor_, [this] { return addresses_(spec_.id); }, changed_, failed_);
  }
  if (!field_) return;
  field_->setObjectName((node.kind == core::PropertyGraphNodeKind::primitive ? "nodeGraphPrimitive_" : "nodeGraphNative_") + QString::fromStdString(spec_.id));
  field_->setAccessibleName(QString::fromUtf8(type_label.data(), qsizetype(type_label.size())) + " · " + QString::fromStdString(node_graph_card_field_label(node, spec_)));
  field_->setToolTip(text_ && !core::graph_is_native(node.kind) ? QString::fromUtf8(node_graph_string_help(node.kind, std::size_t(spec_.id.back() - '0')).data()) : native_field_tooltip(spec_));
  if (!number_) {
    add_node_graph_row_field(*line, *field_, boolean_ ? nullptr : new QLabel(label, this));
  }
  if (!number_ && !color_) bind_property_default(field_, spec_.initial,
      [this, edit](const core::AnimationValue& value) { finish(false); edit(value); finish(false); });
  if (schema_changed_) {
    // Structure rows (Geometry Property's Property, an Image Output's Interpretation, Main and
    // Precision, an image source's Interpretation) edit the graph through the panel and are never keyed.
    const bool image = spec_.id != "@geometry-property";
    const bool source = spec_.id == kNodeGraphImageSourceInterpretation;
    const bool attribute = spec_.id == kNodeGraphRasterizeAttributeName;
    field_->setObjectName(spec_.id == kNodeGraphImageInterpretation ? "nodeGraphImageOutputInterpretation"
                          : spec_.id == kNodeGraphImageMain ? "nodeGraphImageOutputMain"
                          : spec_.id == kNodeGraphImagePrecision ? "nodeGraphImageOutputPrecision"
                          : source ? "nodeGraphImageSourceInterpretation"
                          : attribute ? "nodeGraphRasterizeAttributeName" : "nodeGraphGeometryProperty");
    field_->setAccessibleName(source ? QStringLiteral("Image source Interpretation")
                              : attribute ? QStringLiteral("Rasterize Attribute name")
                              : image ? "Image Output " + QString::fromStdString(spec_.label) : QStringLiteral("Geometry property"));
    if (image) field_->setToolTip(node_graph_image_structure_help(spec_.id));
    showStructure(node); return;
  }
  key_ = component_key(editor_, field_->accessibleName(), [this] { return addresses_(spec_.id); },
      [this] { changed_(); refresh(); }, failed_, this, field_); key_->hide();
  refresh();
}

void NodeGraphNativeRow::refresh() {
  if (!field_ || schema_changed_) return;
  refreshing_ = true;
  const auto addresses = addresses_(spec_.id);
  const bool editable = !addresses.empty() && std::ranges::all_of(addresses,
      [&](const auto& a) { return core::animation_component_editable(editor_.session.document(), a); });
  field_->setEnabled(editable);
  std::optional<core::AnimationValue> first; bool mixed{};
  for (const auto& a : addresses) if (auto value = core::animation_base_value(editor_.session.displayed_document(), a.owner, a.property)) {
    value = node_graph_fx_display(spec_.id, node_graph_noise_display(spec_.id, *value));
    mixed |= first && *first != *value; if (!first) first = value;
  }
  const QSignalBlocker block(field_);
  // Text being typed (committed only on Return, Tab or focus loss) survives ordinary refreshes,
  // as in the shared inspector rows; undo and redo still replace it. Replacing it would drop the
  // typed digits or the selection Tab gave the next field.
  const auto generation = editor_.session.document_restore_generation();
  const bool restored = generation != restore_generation_;
  restore_generation_ = generation;
  const auto* line = number_ ? number_->findChild<QLineEdit*>() : nullptr;
  const bool typing = !restored && number_ && number_->typingActive() && line && line->hasFocus();
  if (number_ && first && !typing && (!number_->hasFocus() || !gesture_)) {
    const double value = std::holds_alternative<double>(*first) ? std::get<double>(*first) : double(std::get<std::int64_t>(*first));
    if (number_->value() != value || number_->property("vectoMixed").toBool() != mixed) set_numeric_mixed(*number_, mixed, value);
  }
  if (boolean_) {
    const auto state = mixed ? Qt::PartiallyChecked : first && std::get<bool>(*first) ? Qt::Checked : Qt::Unchecked;
    if (boolean_->checkState() != state) boolean_->setCheckState(state);
  }
  if (reference_) {
    const auto* value = first ? std::get_if<std::string>(&*first) : nullptr;
    reference_->setReference(value && !value->empty() ? std::optional{core::Uuid{*value}} : std::nullopt);
    reference_->setMixed(mixed);
  }
  if (combo_) {
    int index = -1;
    if (first && !mixed) std::visit([&](const auto& v) {
      using T = std::decay_t<decltype(v)>;
      if constexpr (std::is_same_v<T, std::string>) index = combo_->findData(QString::fromStdString(spec_.id == "direction" && v != "write_property" ? "read_animated" : v));
      else if constexpr (std::is_arithmetic_v<T>) index = static_cast<int>(v);
    }, *first);
    combo_->setCurrentIndex(index);
  }
  if (text_) {
    const auto shown = first && !mixed ? QString::fromStdString(std::get<std::string>(*first)) : QString{};
    if (!text_->hasFocus() || !text_->isModified() || text_->property("graphShownText").toString() != shown) {
      text_->setText(shown); text_->setModified(false);
    }
    text_->setProperty("graphShownText", shown); text_->setProperty("vectoMixed", mixed); text_->setPlaceholderText(mixed ? "—" : "");
  }
  if (color_) {
    if (first) color_->setColor(std::get<core::Color>(*first));
    color_->setMixedColor(mixed);
  }
  key_->refresh(addresses, editable); refreshing_ = false;
}

bool NodeGraphNativeRow::eventFilter(QObject* object, QEvent* event) {
  if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape)
    if (auto* text = qobject_cast<QLineEdit*>(object)) { text->setModified(false); text->clearFocus(); refresh(); return true; }
  return QWidget::eventFilter(object, event);
}
bool NodeGraphNativeRow::begin(QWidget* field) {
  if (starting) starting(this);
  if (gesture_ && active_ != field) finish(false);
  if (!gesture_.begin("Edit Native Graph Settings")) return false;
  active_ = field; return true;
}
void NodeGraphNativeRow::change(const core::AnimationValue& value) {
  if (refreshing_) return;
  if (schema_changed_) {
    // A graph keeps one Main output: it moves by checking Main on another output.
    if (spec_.id == kNodeGraphImageMain && value == core::AnimationValue{false}) {
      const QSignalBlocker block(boolean_);
      boolean_->setChecked(true);
      return;
    }
    if (const auto* flag = std::get_if<bool>(&value)) schema_changed_(*flag ? 1 : 0);
    else if (const auto* index = std::get_if<std::int64_t>(&value)) schema_changed_(int(*index));
    else if (const auto* text = std::get_if<std::string>(&value); text && structure_text) structure_text(*text);
    return;
  }
  const auto result = apply ? apply(value)
      : editor_.node_graphs.edit_graph_values(addresses_(spec_.id), node_graph_fx_canonical(spec_.id, value));
  if (gesture_) { if (!gesture_.check(result)) return; }
  else if (!result.ok) failed_(QString::fromStdString(result.message));
  const QPointer<NodeGraphNativeRow> alive(this); const auto changed = changed_;
  changed(); if (alive) refresh();
}
void NodeGraphNativeRow::finish(bool cancel) { if (cancel) gesture_.cancel(); else gesture_.commit(); }
bool NodeGraphNativeRow::editing() const { return bool(gesture_); }
}
