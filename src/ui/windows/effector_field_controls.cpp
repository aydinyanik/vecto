#include "effector_field_controls.hpp"
#include <QtWidgets/QAbstractSpinBox>
#include "attribute_help.hpp"
#include "inspector_axis_row.hpp"
#include "vecto/core/field_commands.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/image_field_source.hpp"
#include "vecto/core/color_range_field.hpp"
#include "vecto/core/data_source_commands.hpp"
#include "vecto/core/data_table_store.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/spline_3d.hpp"
#include "depth_ai_models.hpp"
#include "depth_ai_status_row.hpp"
#include "optical_flow_status_row.hpp"
#include "object_field_controls.hpp"
#include <QtWidgets/QLineEdit>

#include <initializer_list>
#include <utility>

namespace vecto::ui::windows {

EffectorFieldPropertyControls::EffectorFieldPropertyControls(vecto::core::EditorServices& editor, Mode mode,
                              std::function<void()> committed,
                              std::function<void()> preview,
                              std::function<void(QString)> failed,
                              QWidget* parent,
                              Page page)
  : QScrollArea(parent), editor_(editor), mode_(mode), page_(page),
      committed_(std::move(committed)), preview_(std::move(preview)),
      failed_(std::move(failed)) {
  if (page_ == Page::object)
    audio_controls_ = new SoundAudioControls(editor_, committed_, failed_, this, preview_);
  setFrameShape(QFrame::NoFrame); setWidgetResizable(true); refresh();
}

void EffectorFieldPropertyControls::refresh() {
  if (numeric_edit_ && editor_.session.transaction_active()) return;
  numeric_edit_.release();
  const auto primary = editor_.session.inspected_selection().primary;
  const auto* primary_effector = primary ? editor_.session.document().find_effector(*primary) : nullptr;
  const auto* primary_field = primary ? editor_.session.displayed_document().find_field(*primary) : nullptr;
  const bool retain_noise = primary_field && primary_field->kind == core::FieldKind::noise;
  const bool retain_time = primary_field && primary_field->kind == core::FieldKind::time;
  const bool retain_color_range = primary_field && primary_field->kind == core::FieldKind::color_range;
  const bool retain_population = primary_field && (primary_field->kind == core::FieldKind::point ||
      primary_field->kind == core::FieldKind::particle_property || primary_field->kind == core::FieldKind::object ||
      primary_field->kind == core::FieldKind::curvature || primary_field->kind == core::FieldKind::growth ||
      primary_field->kind == core::FieldKind::automata_data || primary_field->kind == core::FieldKind::data_source);
  const bool retain_text = primary_effector && primary_effector->kind == core::EffectorKind::text;
  const bool retain_profiles = page_ == Page::remap || (primary_field && primary_field->kind == core::FieldKind::sound) || (primary_effector &&
      (primary_effector->kind == core::EffectorKind::step || primary_effector->kind == core::EffectorKind::shader ||
       primary_effector->kind == core::EffectorKind::sampler || primary_effector->kind == core::EffectorKind::sound));
  std::vector<std::string> structure;
  if (retain_time) {
    structure.push_back(time_frames_ ? "frames" : "seconds");
    if (const auto* board = editor_.session.document().owning_artboard(primary_field->id)) structure.push_back(std::to_string(board->timeline.fps));
  }
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (const auto* e = editor_.session.document().find_effector(id); e && e->kind == core::EffectorKind::text) {
      for (const auto& ref : e->text_selections) structure.push_back(ref.owner.text() + ref.key);
      std::set<std::string> outputs;
      for (const auto& [key, v] : e->text_outputs) if (key.starts_with("effector.text.output.")) outputs.insert(key);
      for (const auto& track : editor_.session.document().container_animation_tracks())
        if (track.owner == id && track.property.starts_with("effector.text.output.")) {
          const auto component = core::parse_color_component_property(track.property);
          outputs.emplace(component ? component->color_property : std::string_view(track.property));
        }
      structure.insert(structure.end(), outputs.begin(), outputs.end());
    }
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (const auto* field = editor_.session.displayed_document().find_field(id)) {
      structure.push_back(std::to_string(static_cast<int>(field->kind)));
      // Depth appears as soon as something reads this Field in 3D.
      structure.push_back(core::field_read_in_3d(editor_.session.displayed_document(), id) ? "3d" : "2d");
      // Object Field rows depend on the Attribute and Outside modes and on the Objects list.
      if (field->kind == core::FieldKind::object) {
        structure.push_back(std::string(core::object_field_name(field->object.attribute)));
        structure.push_back(std::string(core::object_field_name(field->object.outside)));
        for (const auto& source : field->object_sources) structure.push_back(source.text());
      }
      // Path Field rows depend on the Output.
      if (field->kind == core::FieldKind::path)
        structure.push_back(std::string(core::object_field_name(field->path_data.output)));
      if (field->kind == core::FieldKind::curvature)
        for (const auto* list : {&field->curvature_sources, &field->curvature_occluders}) {
          structure.emplace_back("|");
          for (const auto& source : *list) structure.push_back(source.text());
        }
      // Data Source Field menus list the source's columns: they follow the source and its loads.
      if (field->kind == core::FieldKind::data_source) {
        const auto& data = field->data_source;
        const auto* entry = editor_.data_sources.store().find(data.source);
        structure.push_back(data.source.text() + "|" + data.column.title + "|" +
                            std::to_string(entry ? entry->revision : 0) + "|" + std::to_string(editor_.session.document().data.sources().size()));
      }
      if (field->kind == core::FieldKind::growth)
        for (const auto* list : {&field->growth_sources, &field->growth_seeds, &field->growth_bridges}) {
          structure.emplace_back("|");
          for (const auto& source : *list) structure.push_back(source.text());
        }
    }
    else if (const auto* effector = editor_.session.displayed_document().find_effector(id); retain_profiles && effector)
      structure.push_back(std::to_string(static_cast<int>(effector->kind)));
  static constexpr std::array<std::string_view, 5> prefixes{
      "effector.", "field.", "scalar_noise.", "transform.", core::kNodeEnabled};
  if (refresh_.update(editor_, page_ == Page::object
          ? editor_.properties.common_properties({}, prefixes)
          : editor_.properties.common_properties({}, std::array{std::string_view(core::kFieldInvert)}),
             std::move(structure), retain_text || retain_profiles || retain_noise || retain_time || retain_population || retain_color_range)) {
    if (primary && editor_.session.displayed_document().find_sound(*primary)) {
      if (audio_controls_) audio_controls_->refresh();
      if (sound_curves_) sound_curves_->refresh();
    }
    InspectorRefresh::refresh_animation(widget());
    return;
  }
  if (audio_controls_) {
    audio_controls_->preview_controls()->setParent(this); audio_controls_->preview_controls()->hide();
    audio_controls_->beat_controls()->setParent(this); audio_controls_->beat_controls()->hide();
    audio_controls_->inspection_controls()->setParent(this); audio_controls_->inspection_controls()->hide();
    audio_controls_->setParent(this); audio_controls_->hide(); audio_controls_->refresh();
  }
  if (sound_curves_) { sound_curves_->setParent(this); sound_curves_->hide(); }
  const bool same_context = displayed_primary_ == primary;
  pending_vertical_scroll_ = same_context ? verticalScrollBar()->value() : 0;
  pending_horizontal_scroll_ = same_context ? horizontalScrollBar()->value() : 0;
  displayed_primary_ = primary;
  auto* page = new QWidget; auto* outer = new QVBoxLayout(page);
  outer->setContentsMargins(8, 8, 8, 8); outer->setSpacing(8);
  if (!primary || (mode_ == Mode::effector && !editor_.session.document().find_effector(*primary)) ||
      (mode_ == Mode::field && !editor_.session.document().find_field(*primary))) {
    outer->addWidget(new QLabel(mode_ == Mode::effector ? QStringLiteral("Select an Effector")
                                                        : QStringLiteral("Select a Field")));
    outer->addStretch(); replace_page(page); return;
  }
  if (mode_ == Mode::effector) {
    auto* heading = new QLabel(QString::fromStdString(std::string(editor_.session.document().name_of(*primary))));
    refresh_.bind_sampled([this, heading, owner = *primary] {
      heading->setText(QString::fromStdString(std::string(editor_.session.document().name_of(owner))));
    });
    heading->setObjectName(QStringLiteral("ResourceAttributesHeading")); outer->addWidget(heading);
  }
  if (page_ == Page::remap) {
    const auto* field = editor_.session.displayed_document().find_field(*primary);
    if (field) {
      auto* form = new QFormLayout;
      form->setContentsMargins(0, 0, 0, 0); outer->addLayout(form);
      if (field->kind == core::FieldKind::data_source) build_data_source_remap(*form);
      add_check(*form, QStringLiteral("Invert"), core::kFieldInvert);
      add_profile_editor(*outer, *primary, field->kind == core::FieldKind::automata_data ? QStringLiteral("Transition Curve") : QStringLiteral("Field Remap"),
                         "remap", field->remap, 0.0, 1.0);
      if (field->kind == vecto::core::FieldKind::path)
        add_profile_editor(*outer, *primary, QStringLiteral("Along Path Remap"),
                           "along-remap", field->path_along_remap, 0.0, 1.0);
      if (field->kind == vecto::core::FieldKind::noise)
        add_profile_editor(*outer, *primary, QStringLiteral("Noise Value Remap"),
                           "noise-remap", field->noise.remap, -1.0, 1.0);
    }
    outer->addStretch(); replace_page(page); return;
  }
  if (mode_ == Mode::field) {
    auto* form = new QFormLayout;
    form->setContentsMargins(0, 0, 0, 0); form->setSpacing(6);
    outer->addLayout(form);
    add_check(*form, QStringLiteral("Enabled"), core::kNodeEnabled);
    build_field(*form, *primary);
  } else add_section(*outer, QStringLiteral("Parameters"), [&](QFormLayout& form) {
    add_check(form, QStringLiteral("Enabled"), vecto::core::kNodeEnabled);
    build_effector(form, *primary);
  });
  add_sound_panels(*outer, page, *primary);
  if (mode_ == Mode::effector) add_text_panels(*outer, *primary);
  if (mode_ == Mode::effector)
    add_section(*outer, QStringLiteral("Effector Placement"), [&](QFormLayout& form) {
      add_number_pair(form, QStringLiteral("Position"), vecto::core::kTransformPositionX,
                      vecto::core::kTransformPositionY);
      add_number(form, QStringLiteral("Rotation"), vecto::core::kTransformRotation, 1.0, QStringLiteral("°"));
      add_number_pair(form, QStringLiteral("Scale"), vecto::core::kTransformScaleX,
                      vecto::core::kTransformScaleY, 100.0, QStringLiteral("%"));
    }, true);
  if (mode_ == Mode::effector) {
    const auto* value = editor_.session.document().find_effector(*primary);
    if (value && value->kind != vecto::core::EffectorKind::target &&
        value->kind != vecto::core::EffectorKind::delete_members)
      add_section(*outer, QStringLiteral("Output Transform"), [&](QFormLayout& form) {
        build_output_transform(form);
      });
    if (value && (value->kind == vecto::core::EffectorKind::step ||
                  value->kind == vecto::core::EffectorKind::shader))
      add_profile_editor(*outer, *primary,
          value->kind == vecto::core::EffectorKind::step
                ? QStringLiteral("Step Remap") : QStringLiteral("Noise Value Remap"),
          value->kind == vecto::core::EffectorKind::step ? "step-remap" : "shader-remap",
          value->kind == vecto::core::EffectorKind::step
            ? value->step_progress_remap : value->shader_noise.remap,
          value->kind == vecto::core::EffectorKind::step ? 0.0 : -1.0, 1.0);
  }
  if (mode_ == Mode::effector) {
    const auto* effector = editor_.session.document().find_effector(*primary);
    if (effector && effector->kind == vecto::core::EffectorKind::sampler)
      add_profile_editor(*outer, *primary, QStringLiteral("Sample Remap"),
          "sampler-remap", effector->sampler_remap, 0.0, 1.0);
    if (effector && effector->kind == vecto::core::EffectorKind::sound)
      add_section(*outer, QStringLiteral("Output Attributes"), [&](QFormLayout& form) {
        add_check(form, QStringLiteral("Use Value as Influence"), "effector.use_value");
        add_number(form, QStringLiteral("Value Offset"), "effector.value", 100.0, QStringLiteral("%"));
        add_output_attributes(form);
      }, true);
  }
  outer->addStretch(); replace_page(page);
}

bool EffectorFieldPropertyControls::choice_or_mixed(std::string_view id, std::string_view choice) {
  const auto current = refresh_.layout_value(id);
  return !current || (std::holds_alternative<std::string>(*current) && std::get<std::string>(*current) == choice);
}

bool EffectorFieldPropertyControls::enabled_or_mixed(std::string_view id) {
  const auto current = refresh_.layout_value(id);
  return !current || (std::holds_alternative<bool>(*current) && std::get<bool>(*current));
}

void EffectorFieldPropertyControls::add_sound_panels(QVBoxLayout& outer, QWidget* page, const core::Uuid& owner) {
  if (!editor_.session.displayed_document().find_sound(owner)) return;
  const bool rhythm = sound_uses_rhythm();
  const bool audio = sound_uses_audio();
  if (!sound_curves_) sound_curves_ = new NodeProfileTabs(editor_,
      {{"sound-envelope", QStringLiteral("Motion F-Curve"),
          QStringLiteral("X: time through the motion. Y: influence, from rest (0) to full effect (1). Matching endpoints avoid jumps when repeating."),
          make_sound_curve_presets()},
       {"sound-response", QStringLiteral("Audio Response F-Curve"),
        QStringLiteral("Remap band amplitude after floor and gain. X is normalized level; Y is influence.")}},
      QStringLiteral("SoundEnvelopeTabs"), committed_, failed_, page, preview_);
  sound_curves_->refresh();
  sound_curves_->setTabVisible(0, rhythm); sound_curves_->setTabVisible(1, audio);
  outer.addWidget(sound_curves_); sound_curves_->show();
  if (audio_controls_ && !audio && audio_controls_->preview_controls()->has_source()) {
    outer.addWidget(audio_controls_->preview_controls()); audio_controls_->preview_controls()->show();
  }
  if (rhythm) add_section(outer, QStringLiteral("Advanced"), [&](QFormLayout& form) { build_sound_advanced(form); }, true);
  if (audio_controls_) add_section(outer, QStringLiteral("Signal Inspection"), [&](QFormLayout& form) {
    form.addRow(audio_controls_->inspection_controls()); audio_controls_->inspection_controls()->show();
  }, true);
}

void EffectorFieldPropertyControls::replace_page(QWidget* page) {
  constrain_property_content(page);
  if (auto* previous = takeWidget()) previous->deleteLater();
  setWidget(page);
  verticalScrollBar()->setValue(std::min(
      pending_vertical_scroll_, verticalScrollBar()->maximum()));
  horizontalScrollBar()->setValue(std::min(
      pending_horizontal_scroll_, horizontalScrollBar()->maximum()));
}

std::optional<vecto::core::PropertyValue> EffectorFieldPropertyControls::value(std::string_view id) const {
  return refresh_.value(id);
}

bool EffectorFieldPropertyControls::animatable(std::string_view id) const {
  const auto* property = refresh_.property(id);
  return property && property->animatable;
}

QWidget* EffectorFieldPropertyControls::property_label(QString label,QWidget* field,std::string_view id,QWidget* parent) {
  auto* row = authored_property_label(editor_,std::string(id),std::move(label),field,parent,
      animatable(id),committed_,failed_);
  for (auto* child : row->findChildren<QWidget*>())
    if (auto* key = dynamic_cast<AnimationKeyButton*>(child)) key->setBeforeCommand([this] { commit_number(); });
  return row;
}

void EffectorFieldPropertyControls::apply(std::string_view id, vecto::core::PropertyValue value) {
  const auto result = editor_.properties.set_properties({{std::string(id), std::move(value)}});
  if (!result.ok) failed_(QString::fromStdString(result.message)); else committed_();
}

std::optional<vecto::core::PropertyValue> EffectorFieldPropertyControls::default_value(std::string_view id) const {
  std::optional<core::EffectorKind> effector;
  std::optional<core::FieldKind> field;
  if (const auto primary = editor_.session.inspected_selection().primary) {
    if (const auto* value = editor_.session.document().find_effector(*primary)) effector = value->kind;
    if (const auto* value = editor_.session.displayed_document().find_field(*primary)) field = value->kind;
  }
  return effector_field_default_value(id, effector, field);
}

auto EffectorFieldPropertyControls::number_spec(std::string_view id, double scale) const -> NumberSpec {
  if (const auto spec = time_number_spec(id, scale)) return *spec;
  const auto value = default_value(id);
  const double initial = value && std::holds_alternative<double>(*value) ? std::get<double>(*value) * scale : 0.0;
  // This page's placement rows keep their own presentation.
  if (id.starts_with("transform.")) return {-1'000'000.0, 1'000'000.0, initial, 0.1, 3, false};
  const auto& definition = *core::find_property_definition(id);
  return {definition.minimum * scale, definition.maximum * scale, initial, definition.step * scale,
          definition.decimals, definition.decimals == 0};
}

bool EffectorFieldPropertyControls::stream_number(std::string_view id, double value) {
  if (!numeric_edit_.begin(mode_ == Mode::effector ? "Effector Attributes" : "Field Attributes") ||
      !numeric_edit_.check(editor_.properties.stream_properties({{std::string(id), value}}))) return false;
  preview_(); return true;
}

void EffectorFieldPropertyControls::commit_number() { numeric_edit_.commit(); }

void EffectorFieldPropertyControls::cancel_number() { numeric_edit_.cancel(); }

vecto::core::PropertyDescriptor EffectorFieldPropertyControls::descriptor(std::string_view id) const {
  if (const auto* property = refresh_.property(id)) return *property;
  vecto::core::PropertyDescriptor result;
  result.id = id;
  if (const auto* definition = core::find_property_definition(id)) {
    result.label = definition->label;
    result.type = definition->type;
  }
  return result;
}

bool EffectorFieldPropertyControls::legacy_number(std::string_view id) {
  return id.starts_with("field.time.") || id.starts_with("transform.");
}

vecto::ui::NumericField* EffectorFieldPropertyControls::make_number(QString label, std::string_view id,
                                      double scale, QString suffix, QWidget* parent) {
  if (!legacy_number(id)) {
    auto* row = rows_.number(descriptor(id), parent, std::move(label));
    if (const auto companion = core::color_range_companion_property(id); !companion.empty()) {
      auto* field = row->editor();
      refresh_.bind_sampled([this, field, key = std::string(id), companion,
                            generation = editor_.session.document_restore_generation()]() mutable {
        const auto restored = generation != editor_.session.document_restore_generation();
        generation = editor_.session.document_restore_generation();
        if (const auto* line = field->findChild<QLineEdit*>(); !restored && field->typingActive() &&
            line && line->hasFocus() && line->isModified()) return;
        const auto other = value(companion);
        const auto* bound = other ? std::get_if<double>(&*other) : nullptr;
        const auto current = value(key);
        const auto* number = current ? std::get_if<double>(&*current) : nullptr;
        const auto shown = number ? std::optional{*number * 100} : std::nullopt;
        const bool minimum = key.ends_with("_min");
        double low = !minimum && bound ? std::clamp(*bound * 100, 0.0, 100.0) : 0.0;
        double high = minimum && bound ? std::clamp(*bound * 100, 0.0, 100.0) : 100.0;
        // Independent tracks can cross: display their samples faithfully; edits still clamp.
        if (shown) { low = std::min(low, *shown); high = std::max(high, *shown); }
        if (field->minimum() == low && field->maximum() == high) return;
        const QSignalBlocker blocker(field);
        field->setRange(low, high);
        // The value binding ran under the old bounds; restore it after a bound changes.
        const auto* property = refresh_.property(key);
        set_numeric_mixed(*field, !property || property->mixed, shown);
      });
    }
    return row;
  }
  const auto spec = number_spec(id, scale);
  auto* scrub = vecto::ui::make_numeric_field(label, spec.default_value, {.minimum=spec.minimum,
      .maximum=spec.maximum, .decimals=spec.decimals, .step=spec.step, .keyboard_tracking=false}, parent);
  scrub->setObjectName(QStringLiteral("EffectorFieldScrub_") + QString::fromUtf8(id));
  auto* field = scrub->editor();
  field->setSuffix(std::move(suffix));
  refresh_.bind(id, [this, field, key = std::string(id), scale] {
    const QSignalBlocker blocker(field);
    const auto common = value(key);
    const auto restore = common && std::holds_alternative<double>(*common)
        ? std::optional{std::get<double>(*common) * scale} : std::nullopt;
    field->setProperty("vectoMixed", !restore.has_value());
    field->setSpecialValueText(restore ? QString{} : QStringLiteral("—"));
    field->setValue(restore.value_or(field->minimum()));
    field->setEditingCanceledCallback([this, field, restore] {
      { const QSignalBlocker blocker(field); field->setProperty("vectoMixed", !restore.has_value());
        field->setSpecialValueText(restore ? QString{} : QStringLiteral("—"));
        field->setValue(restore.value_or(field->minimum())); }
      cancel_number();
    });
  });
  connect(field, &QDoubleSpinBox::valueChanged, field,
      [this, key = std::string(id), scale, integral = spec.integral](double raw) {
        const double adjusted = integral ? std::round(raw) : raw;
        (void)stream_number(key, adjusted / scale);
      });
  connect(field, &QDoubleSpinBox::editingFinished, field, [this] { commit_number(); });
  if(auto* key=authored_property_key(editor_,std::string(id),committed_,failed_,field,scrub,animatable(id))) {
    key->setBeforeCommand([this] { commit_number(); });
    scrub->setLeadingWidget(key);
  }
  return scrub;
}

QWidget* EffectorFieldPropertyControls::add_number(QFormLayout& form, QString label, std::string_view id,
                double scale, QString suffix) {
  auto* row = make_number(std::move(label), id, scale, std::move(suffix), form.parentWidget());
  form.addRow(row); return row;
}

QWidget* EffectorFieldPropertyControls::add_number_pair(QFormLayout& form, QString group, std::string_view x,
                     std::string_view y, double scale, QString suffix) {
  auto* row = new QWidget(form.parentWidget());
  fill_axis_row(*row, {make_number(group + QStringLiteral(" · X"), x, scale, suffix, row),
                       make_number(QStringLiteral("Y"), y, scale, suffix, row)});
  form.addRow(row); return row;
}

QWidget* EffectorFieldPropertyControls::add_number_axes(QFormLayout& form, QString group, std::string_view x,
                     std::string_view y, std::string_view z, double scale, QString suffix) {
  auto* row = new QWidget(form.parentWidget());
  fill_axis_row(*row, {make_number(group + QStringLiteral(" · X"), x, scale, suffix, row),
                       make_number(QStringLiteral("Y"), y, scale, suffix, row),
                       make_number(QStringLiteral("Z"), z, scale, suffix, row)});
  form.addRow(row); return row;
}

QWidget* EffectorFieldPropertyControls::add_numbers(QFormLayout& form, const NumberRow& first, const NumberRow& second) {
  auto* row = new QWidget(form.parentWidget()); auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(6);
  for (const auto* number : {&first, &second})
    layout->addWidget(make_number(number->label, number->id, number->scale, number->suffix, row), 1);
  form.addRow(row); return row;
}

void EffectorFieldPropertyControls::add_group(QFormLayout& form, QString title) {
  form.addRow(new AttributeGroupTitle(title, form.parentWidget()));
}

QFormLayout& EffectorFieldPropertyControls::add_fold(QFormLayout& form, QString title) {
  QFormLayout* rows{};
  const auto key = title.toStdString();
  auto* section = new CollapsibleAttributeSection(title, [&](QWidget* parent) {
    auto* body = new QWidget(parent);
    rows = new QFormLayout(body);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setHorizontalSpacing(form.horizontalSpacing()); rows->setVerticalSpacing(form.verticalSpacing());
    return body;
  }, form.parentWidget());
  section->setDefaultExpanded(false);
  if (const auto saved = expanded_sections_.find(key); saved != expanded_sections_.end()) section->setExpanded(saved->second);
  connect(section->findChild<QToolButton*>("attributeSectionHeader"), &QToolButton::toggled,
      section, [this, key](bool expanded) { expanded_sections_[key] = expanded; });
  form.addRow(section);
  return *rows;
}

void EffectorFieldPropertyControls::bind_choice_reset(QWidget* field, std::string_view id) {
  if (const auto value = default_value(id))
    bind_property_reset(field, [this, key = std::string(id), value = *value] {
      apply(key, value);
    });
}

QWidget* EffectorFieldPropertyControls::add_check(QFormLayout& form, QString label, std::string_view id) {
  return rows_.add_boolean(form, descriptor(id), std::move(label));
}

QComboBox* EffectorFieldPropertyControls::add_combo(QFormLayout& form, QString label, std::string_view id,
               const std::vector<std::pair<const char*, const char*>>& options) {
  std::vector<std::pair<QString, QString>> items;
  for (const auto& [key, text] : options) items.emplace_back(QString::fromUtf8(key), QString::fromUtf8(text));
  const auto summary = descriptor(id);
  auto* combo = rows_.choice(summary, form.parentWidget(), std::move(items), {}, label);
  form.addRow(rows_.label(std::move(label), combo, summary), combo);
  return combo;
}

void EffectorFieldPropertyControls::add_reference(QFormLayout& form, QString label, std::string_view id) {
  auto* field = rows_.reference(descriptor(id), form.parentWidget(), label);
  field->setObjectName(QString::fromUtf8(id.data(), static_cast<int>(id.size())));
  form.addRow(property_label(std::move(label), field, id, form.parentWidget()), field);
}

void EffectorFieldPropertyControls::add_output_attributes(QFormLayout& form) {
  add_numbers(form, {QStringLiteral("Source Offset"), vecto::core::kEffectorSourceOffset},
              {QStringLiteral("Time Offset"), vecto::core::kEffectorTimeOffset, 1.0, QStringLiteral(" f")});
  add_number(form, QStringLiteral("Draw Order"), vecto::core::kEffectorDrawOrder);
  add_number(form, QStringLiteral("Opacity"), vecto::core::kEffectorOpacity, 100.0, QStringLiteral("%"));
  add_numbers(form, {QStringLiteral("Hue"), vecto::core::kEffectorHue, 1.0, QStringLiteral("°")},
              {QStringLiteral("Saturation"), vecto::core::kEffectorSaturation, 100.0, QStringLiteral("%")});
  add_number(form, QStringLiteral("Lightness"), vecto::core::kEffectorLightness, 100.0, QStringLiteral("%"));
}

void EffectorFieldPropertyControls::build_effector(QFormLayout& form, const vecto::core::Uuid& id) {
  using Kind = core::EffectorKind;
  const auto* effector = editor_.session.document().find_effector(id); if (!effector) return;
  if (effector->kind == Kind::sound) {
    build_sound(form);
    return;
  }
  if (effector->kind == Kind::delete_members) { add_check(form,QStringLiteral("Use Value as Influence"),"effector.use_value"); return; }
  if (effector->kind == Kind::target) {
    add_check(form,QStringLiteral("Use Value as Influence"),"effector.use_value");
    add_number(form,QStringLiteral("Value Offset"),"effector.value",100.0,QStringLiteral("%"));
    add_number(form, QStringLiteral("Occurrence Opacity"), vecto::core::kEffectorOpacity, 100.0, QStringLiteral("%"));
    add_combo(form, QStringLiteral("Aim Axis"), vecto::core::kEffectorTargetAxis,
              {{"x+","X+"},{"x-","X-"},{"y+","Y+"},{"y-","Y-"}});
    add_reference(form, QStringLiteral("Target"), vecto::core::kEffectorTarget);
    add_number_pair(form, QStringLiteral("Target Point"), vecto::core::kEffectorTargetX,
                    vecto::core::kEffectorTargetY); return;
  }
  // The kind's own settings come first; the shared output attributes follow.
  if (effector->kind == Kind::sampler) {
    add_group(form, QStringLiteral("Sampler"));
    add_combo(form, QStringLiteral("Output"), "effector.sampler.output",
        {{"color","Color"},{"scalar","Scalar"}});
    add_combo(form, QStringLiteral("Component"), "effector.sampler.channel",
        {{"red","Red"},{"green","Green"},{"blue","Blue"},{"alpha","Alpha"},
         {"luminance","Luminance"},{"hue","Hue"},{"saturation","Saturation"},{"value","HSV Value"}});
  } else if (effector->kind == Kind::random) {
    add_group(form, QStringLiteral("Random"));
    add_number(form, QStringLiteral("Seed"), vecto::core::kEffectorSeed);
    add_numbers(form, {QStringLiteral("Phase"), vecto::core::kEffectorPhase}, {QStringLiteral("Speed"), vecto::core::kEffectorSpeed});
    add_check(form, QStringLiteral("Loop Phase"), vecto::core::kEffectorLoopPhase);
  } else if (effector->kind == Kind::step) {
    add_group(form, QStringLiteral("Step"));
    add_numbers(form, {QStringLiteral("Start"), vecto::core::kEffectorStepStart, 100.0, QStringLiteral("%")},
                {QStringLiteral("End"), vecto::core::kEffectorStepEnd, 100.0, QStringLiteral("%")});
  } else if (effector->kind == Kind::shader) {
    add_group(form, QStringLiteral("Shader"));
    add_noise(form); add_number(form, QStringLiteral("Phase"), vecto::core::kEffectorPhase);
    add_check(form, QStringLiteral("Loop Phase"), vecto::core::kEffectorLoopPhase);
    add_number_pair(form, QStringLiteral("Size"), vecto::core::kEffectorShaderSizeX,
                    vecto::core::kEffectorShaderSizeY);
  } else if (effector->kind == Kind::spline) {
    add_group(form, QStringLiteral("Path"));
    add_reference(form, QStringLiteral("Path"), vecto::core::kEffectorSpline);
    add_number(form, QStringLiteral("Contour"), vecto::core::kEffectorSplineContour);
    add_numbers(form, {QStringLiteral("Start"), vecto::core::kEffectorSplineStart, 100.0, QStringLiteral("%")},
                {QStringLiteral("End"), vecto::core::kEffectorSplineEnd, 100.0, QStringLiteral("%")});
    add_numbers(form, {QStringLiteral("Along Offset"), vecto::core::kEffectorSplineAlongOffset},
                {QStringLiteral("Normal Offset"), vecto::core::kEffectorSplineNormalOffset});
    add_check(form, QStringLiteral("Loop"), vecto::core::kEffectorSplineLoop);
    add_check(form, QStringLiteral("Reverse"), vecto::core::kEffectorSplineReverse);
    add_combo(form, QStringLiteral("Orientation"), vecto::core::kEffectorSplineOrientation,
              {{"fixed","Fixed"},{"tangent","Tangent"}});
    add_combo(form, QStringLiteral("Single Copy Position"), vecto::core::kEffectorSplineSingle,
              {{"start","Start"},{"middle","Middle"},{"end","End"}});
    auto& variation = add_fold(form, QStringLiteral("Variation"));
    add_numbers(variation, {QStringLiteral("Along Variation"), vecto::core::kEffectorSplineOffsetVariation},
                {QStringLiteral("Normal Variation"), vecto::core::kEffectorSplineNormalVariation});
    add_number(variation, QStringLiteral("Seed"), vecto::core::kEffectorSeed);
  }
  add_group(form, QStringLiteral("Output Attributes"));
  add_check(form,QStringLiteral("Use Value as Influence"),"effector.use_value");
  add_number(form,QStringLiteral("Value Offset"),"effector.value",100.0,QStringLiteral("%"));
  add_output_attributes(form);
}

void EffectorFieldPropertyControls::build_object_field(QFormLayout& form, const vecto::core::FieldIntent& field) {
  using A = vecto::core::ObjectFieldAttribute;
  const auto attribute = field.object.attribute;
  add_group(form, QStringLiteral("Source"));
  add_object_field_sources(form, editor_, committed_, failed_, &refresh_);
  add_combo(form, QStringLiteral("Hierarchy"), "field.object.hierarchy",
      {{"per_root", "Per Root"}, {"per_object", "Per Object"}})->setToolTip(
      QStringLiteral("Per Root samples each listed object with its children as one object. "
                     "Per Object samples every listed object and descendant separately."));
  add_combo(form, QStringLiteral("Attribute"), "field.object.attribute",
      {{"velocity", "Velocity"}, {"speed", "Speed"}, {"acceleration", "Acceleration"},
       {"displacement", "Displacement"}, {"angular_velocity", "Angular Velocity"}, {"scale_rate", "Scale Rate"},
       {"position", "Position"}, {"rotation", "Rotation"}, {"scale", "Scale"}, {"origin", "Origin"},
       {"opacity", "Opacity"}, {"bounds_size", "Bounds Size"}, {"area", "Area"},
       {"local_coordinate", "Local Coordinate"}, {"distance_from_origin", "Distance from Origin"},
       {"angle_around_origin", "Angle around Origin"}, {"distance_to_edge", "Distance to Edge"},
       {"coverage", "Coverage"}, {"object_index", "Object Index"}, {"random", "Random"},
       {"hierarchy_depth", "Hierarchy Depth"}, {"stacking_order", "Stacking Order"}});
  if (vecto::core::object_field_vector(attribute))
    add_combo(form, QStringLiteral("Component"), "field.object.component",
        {{"whole", "Whole (XY)"}, {"x", "X"}, {"y", "Y"}, {"length", "Length"}, {"angle", "Angle"}});
  if (attribute == A::position || attribute == A::rotation || attribute == A::scale || attribute == A::bounds_size ||
      attribute == A::velocity || attribute == A::acceleration || attribute == A::displacement)
    add_combo(form, QStringLiteral("Space"), "field.object.space", {{"world", "World"}, {"local", "Local (Parent)"}});
  if (attribute == A::local_coordinate)
    add_combo(form, QStringLiteral("Coordinates"), "field.object.coordinates",
        {{"bounds_uv", "Bounds UV"}, {"local_units", "Local Units"}});
  if (attribute == A::displacement)
    add_number(form, QStringLiteral("Reference Frame"), "field.object.reference_frame")->setToolTip(
        QStringLiteral("Displacement is the movement since this frame."));
  add_group(form, QStringLiteral("Sampling"));
  add_combo(form, QStringLiteral("Overlap"), "field.object.overlap",
      {{"topmost", "Topmost"}, {"maximum", "Maximum"}, {"average", "Average"}, {"sum", "Sum"}});
  add_combo(form, QStringLiteral("Outside"), "field.object.outside", {{"none", "None"}, {"spread", "Spread"}})->setToolTip(
      QStringLiteral("None leaves areas outside the objects untouched. Spread fades each object's influence "
                     "softly out to Radius; Blur softens it further so neighbouring objects blend."));
  if (field.object.outside == vecto::core::ObjectFieldOutside::spread)
    add_numbers(form, {QStringLiteral("Radius"), "field.object.radius"}, {QStringLiteral("Blur"), "field.object.blur"});
  add_group(form, QStringLiteral("Input Range"));
  add_numbers(form, {QStringLiteral("Input Min"), "field.object.input_low"},
              {QStringLiteral("Input Max"), "field.object.input_high"});
}

void EffectorFieldPropertyControls::build_curvature_field(QFormLayout& form) {
  const auto percent = [](QString label, std::string_view id) { return NumberRow{std::move(label), id, 100.0, QStringLiteral("%")}; };
  add_group(form, QStringLiteral("Sources"));
  add_field_object_list(form, editor_, kCurvatureFieldSources, committed_, failed_, &refresh_);
  add_group(form, QStringLiteral("Ambient Occlusion"));
  add_combo(form, QStringLiteral("Normals"), "field.curvature.mode",
      {{"concave", "Regular (Concave)"}, {"convex", "Invert Normal (Convex)"}, {"both", "Both"}});
  add_numbers(form, {QStringLiteral("Distance"), "field.curvature.occlusion_distance"},
              {QStringLiteral("Spread"), "field.curvature.spread"});
  if (auto* spread = findChild<QWidget*>(QStringLiteral("EffectorFieldScrub_field.curvature.spread")))
    spread->setToolTip(QStringLiteral("Concentrates AO rays around the normal: 0 is a tight ray; 1 covers the full hemisphere."));
  add_numbers(form, percent(QStringLiteral("Concave Strength"), "field.curvature.concave_strength"),
              percent(QStringLiteral("Convex Strength"), "field.curvature.convex_strength"));
  add_number(form, QStringLiteral("Threshold"), "field.curvature.threshold", 100.0, QStringLiteral("%"));
  add_number(form, QStringLiteral("Falloff"), "field.curvature.falloff");
  add_combo(form, QStringLiteral("Side"), "field.curvature.side",
      {{"inside", "Inside"}, {"outside", "Outside"}, {"both", "Both"}});
  add_group(form, QStringLiteral("Occluders"));
  add_number(form, QStringLiteral("Bias"), "field.curvature.bias");
  add_combo(form, QStringLiteral("Occlusion Sources"), "field.curvature.occlusion_sources",
      {{"self", "Self"}, {"other_sources", "Other Sources"}, {"both", "Both"}});
  add_field_object_list(form, editor_, kCurvatureFieldOccluders, committed_, failed_, &refresh_);
}

void EffectorFieldPropertyControls::build_growth_field(QFormLayout& form) {
  const auto percent = [](QString label, std::string_view id) { return NumberRow{std::move(label), id, 100.0, QStringLiteral("%")}; };
  add_group(form, QStringLiteral("Sources"));
  add_field_object_list(form, editor_, kGrowthFieldSources, committed_, failed_, &refresh_);
  add_reference(form, QStringLiteral("Image Source"), vecto::core::kFieldImageReference);
  add_combo(form, QStringLiteral("Source Stage"), "field.growth.source_stage",
      {{"final_output", "Final Output"}, {"pre_fx", "Pre-FX"}});
  add_group(form, QStringLiteral("Growth"));
  add_numbers(form, {QStringLiteral("Speed"), "field.growth.speed"}, {QStringLiteral("Delay"), "field.growth.delay"});
  add_field_object_list(form, editor_, kGrowthFieldSeeds, committed_, failed_, &refresh_);
  add_number(form, QStringLiteral("Start Radius"), "field.growth.seed_radius");
  add_group(form, QStringLiteral("Output"));
  add_combo(form, QStringLiteral("Output"), "field.growth.output",
      {{"reveal", "Reveal"}, {"age", "Age"}, {"front", "Front"}, {"arrival", "Arrival"},
       {"speed_map", "Speed Map"}, {"direction", "Direction"}});
  add_numbers(form, {QStringLiteral("Trail Length"), "field.growth.trail_length"},
              {QStringLiteral("Softness"), "field.growth.softness"});
  add_numbers(form, {QStringLiteral("Push"), "field.growth.push"},
              {QStringLiteral("Direction Smoothing"), "field.growth.direction_smoothing"});
  add_group(form, QStringLiteral("Rings"));
  add_combo(form, QStringLiteral("Outline"), "field.growth.outline", {{"alpha", "Alpha"}, {"edges", "Edges"}});
  add_numbers(form, percent(QStringLiteral("Threshold"), "field.growth.threshold"),
              {QStringLiteral("Smoothness"), "field.growth.smoothness"});
  add_numbers(form, {QStringLiteral("Ring Count"), "field.growth.ring_count"},
              {QStringLiteral("Ring Width"), "field.growth.ring_width"});
  add_numbers(form, percent(QStringLiteral("Ring Softness"), "field.growth.ring_softness"),
              {QStringLiteral("Edge Inset"), "field.growth.edge_inset"});
  add_number(form, QStringLiteral("Ring Influence"), "field.growth.ring_influence", 100.0, QStringLiteral("%"));
  add_numbers(form, percent(QStringLiteral("Speed Variation"), "field.growth.ring_speed_variation"),
              {QStringLiteral("Variation Seed"), "field.growth.ring_speed_seed"});
  add_check(form, QStringLiteral("Ring Walk"), "field.growth.ring_walk");
  add_number(form, QStringLiteral("Wall Delay"), "field.growth.ring_wall_delay", 100.0, QStringLiteral("%"));
  add_group(form, QStringLiteral("Borders & Bridges"));
  add_number(form, QStringLiteral("Gap Speed"), "field.growth.gap_speed", 100.0, QStringLiteral("%"));
  add_field_object_list(form, editor_, kGrowthFieldBridges, committed_, failed_, &refresh_);
  add_number(form, QStringLiteral("Bridge Thickness"), "field.growth.bridge_thickness");
  add_group(form, QStringLiteral("Solve"));
  add_numbers(form, percent(QStringLiteral("Resolution"), "field.growth.resolution"),
              {QStringLiteral("Solve Frame"), "field.growth.solve_frame"});
  add_check(form, QStringLiteral("Re-solve Every Frame"), "field.growth.resolve_every_frame");
}

void EffectorFieldPropertyControls::build_field(QFormLayout& form, const vecto::core::Uuid& id) {
  const auto* field = editor_.session.displayed_document().find_field(id); if (!field) return;
  std::vector<std::pair<const char*, const char*>> kinds;
  for (const auto& entry : kFieldCreationCatalog)
    kinds.emplace_back(vecto::core::field_kind_name(entry.kind).data(), entry.name);
  add_combo(form, QStringLiteral("Type"), vecto::core::kFieldKind, kinds);
  if (field->kind == core::FieldKind::automata_data) {
    add_group(form, QStringLiteral("Transition"));
    add_numbers(form, {QStringLiteral("Duration"), "field.automata.duration"},
                {QStringLiteral("Delay"), "field.automata.delay"});
    add_group(form, QStringLiteral("Timing Variation"));
    add_numbers(form, {QStringLiteral("Amount"), "field.automata.variation"},
                {QStringLiteral("Seed"), "field.automata.seed"});
  }
  if (field->kind == vecto::core::FieldKind::ellipse ||
      field->kind == vecto::core::FieldKind::rectangle ||
      field->kind == vecto::core::FieldKind::noise) {
    add_number_pair(form, QStringLiteral("Size"), vecto::core::kFieldSizeX,
                    vecto::core::kFieldSizeY);
    // Local Z extent, shown once something reads this Field in 3D (particles-3d.md 7.5).
    if (vecto::core::field_read_in_3d(editor_.session.displayed_document(), id)) {
      auto* depth = add_number(form, QStringLiteral("Depth"), vecto::core::kFieldDepth);
      const auto help = QString::fromUtf8(vecto::core::kFieldDepth);
      bind_attribute_help(depth, help);
      for (auto* editor : depth->findChildren<QAbstractSpinBox*>()) bind_attribute_help(editor, help);
    }
  } else if (field->kind == vecto::core::FieldKind::radial)
    add_number(form, QStringLiteral("Diameter"), vecto::core::kFieldSizeX);
  else if (field->kind == vecto::core::FieldKind::linear)
    add_number(form, QStringLiteral("Width"), vecto::core::kFieldSizeX);
  if (field->kind == vecto::core::FieldKind::time) { build_time_field(form, id); return; }
  if (field->kind == vecto::core::FieldKind::sound) { build_sound(form); return; }
#include "population_field_controls.inc"
  if (field->kind == vecto::core::FieldKind::object) { build_object_field(form, *field); return; }
  if (field->kind == vecto::core::FieldKind::curvature) { build_curvature_field(form); return; }
  if (field->kind == vecto::core::FieldKind::growth) { build_growth_field(form); return; }
  if (field->kind == vecto::core::FieldKind::data_source) { build_data_source_field(form, *field); return; }
  if (field->kind == vecto::core::FieldKind::index) {
    add_combo(form, QStringLiteral("Counts"), vecto::core::kFieldIndexPopulation,
      {{"element", "Elements"}, {"repeat-iteration", "Repeat Iterations"}})->setToolTip(
        QStringLiteral("Elements counts letters, curves or clones. Repeat Iterations goes from 0% at the "
                       "first result of the enclosing Repeat to 100% at the last; outside Repeat it is one item."));
    add_number(form, QStringLiteral("Modulo"), vecto::core::kFieldIndexModulo)->setToolTip(
        QStringLiteral("Repeat the 0–100% ramp every N items. 0 uses the full population; "
                       "1 uses Single Item 100%. Example: 3 gives 0%, 50%, 100%, then repeats."));
    add_check(form, QStringLiteral("Single Item 100%"), vecto::core::kFieldIndexSingleFull);
  }
  if (field->kind == vecto::core::FieldKind::paint) {
    add_group(form, QStringLiteral("Field"));
    add_number(form, QStringLiteral("Blur"), vecto::core::kFieldPaintBlur)->setToolTip(
        QStringLiteral("Softens the painted values by this many local units when sampled"));
    add_paint_field_controls(form, editor_, committed_, failed_, &refresh_);
  }
  if (field->kind == vecto::core::FieldKind::image) {
    add_reference(form, QStringLiteral("Image Source"), vecto::core::kFieldImageReference);
    add_combo(form, QStringLiteral("Channel"), vecto::core::kFieldImageChannel,
      {{"red","Red"},{"green","Green"},{"blue","Blue"},{"alpha","Alpha"},
       {"hue","Hue"},{"saturation","Saturation"},{"luma","Luma"},{"value","Value"}});

  }
  if (field->kind == core::FieldKind::color_range) {
    add_reference(form, "Image / Paint / Drawing Source", core::kFieldImageReference);
    const auto add_range = [&](QString title,
        std::initializer_list<std::pair<const char*, std::string_view>> properties) {
      auto* row = new QWidget(form.parentWidget());
      row->setObjectName(QStringLiteral("ColorRangeRow_") + title);
      auto* layout = new QHBoxLayout(row);
      layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(6);
      for (const auto& [label, member] : properties) {
        const auto id = std::string("field.color_range.") + std::string(member);
        auto* number = make_number(QString::fromUtf8(label), id, 1.0, {}, row);
        number->editor()->setAccessibleName(QString::fromStdString(descriptor(id).label));
        layout->addWidget(number, 1);
      }
      form.addRow(new AttributeGroupTitle(title, form.parentWidget()));
      form.addRow(row);
    };
    add_range(QStringLiteral("Hue"), {{"Center", "hue_center"}, {"Width", "hue_width"}, {"Softness", "hue_softness"}});
    add_range(QStringLiteral("Saturation"), {{"Min", "saturation_min"}, {"Max", "saturation_max"}, {"Softness", "saturation_softness"}});
    add_range(QStringLiteral("Brightness"), {{"Min", "brightness_min"}, {"Max", "brightness_max"}, {"Softness", "brightness_softness"}});
#define COLOR_RANGE_NUMBER(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE)
#define COLOR_RANGE_BOOL(MEMBER, DEFAULT, LABEL) add_check(form, LABEL, "field.color_range." #MEMBER);
#include "vecto/core/color_range_field_properties.inc"
#undef COLOR_RANGE_NUMBER
#undef COLOR_RANGE_BOOL
  }
  if (field->kind == core::FieldKind::depth_ai) {
    add_group(form, QStringLiteral("Source"));
    add_reference(form, QStringLiteral("Image Source"), core::kFieldImageReference);
    add_group(form, QStringLiteral("Analysis"));
    // The list is a user-editable file. A saved model that left the list stays selectable.
    const auto models = depth_ai_models().models;
    std::vector<std::pair<std::string, std::string>> names;
    for (const auto& model : models) {
      if (!depth_ai_model_is_camera_tracking(model)) names.emplace_back(model.id.toStdString(), model.name.toStdString());
    }
    if (std::ranges::find(names, field->depth_ai_model, &std::pair<std::string, std::string>::first) == names.end()) {
      names.emplace_back(field->depth_ai_model, field->depth_ai_model);
    }
    std::vector<std::pair<const char*, const char*>> options;
    for (const auto& [id, name] : names) options.emplace_back(id.c_str(), name.c_str());
    add_combo(form, QStringLiteral("Model"), core::kFieldDepthAiModel, options);
    add_depth_ai_status_row(form, editor_, field->id);
  }
  if (field->kind == core::FieldKind::optical_flow) {
    add_group(form, QStringLiteral("Source"));
    add_reference(form, QStringLiteral("Video Source"), core::kFieldImageReference);
    add_combo(form, QStringLiteral("Mode"), "field.optical_flow.mode",
        {{"per_frame", "Per Frame"}, {"accumulated", "Accumulated"}});
    add_combo(form, QStringLiteral("Time Base"), "field.optical_flow.time_base",
        {{"timeline_frame", "Timeline Frame"}, {"source_frame", "Source Frame"}});
    add_group(form, QStringLiteral("Output"));
    add_combo(form, QStringLiteral("Output"), "field.optical_flow.output",
        {{"magnitude", "Magnitude"}, {"direction", "Direction"}, {"x", "X"}, {"y", "Y"}, {"confidence", "Confidence"}});
    add_numbers(form, {QStringLiteral("Gain"), "field.optical_flow.gain"},
                {QStringLiteral("Full Magnitude"), "field.optical_flow.full_magnitude"});
    add_number(form, QStringLiteral("Deadzone"), "field.optical_flow.deadzone");
    add_combo(form, QStringLiteral("Camera Motion"), "field.optical_flow.camera_motion",
        {{"keep", "Keep"}, {"translation", "Subtract Translation"}, {"similarity", "Subtract Similarity"}});
    add_combo(form, QStringLiteral("Map"), "field.optical_flow.map",
        {{"auto", "Auto"}, {"forward", "Forward"}, {"inverse", "Inverse"}});
    add_combo(form, QStringLiteral("Lost Content"), "field.optical_flow.lost_content",
        {{"hold", "Hold"}, {"zero", "Zero"}});
    auto& analysis = add_fold(form, QStringLiteral("Analysis"));
    add_number(analysis, QStringLiteral("Reference Frame"), core::kFieldOpticalFlowReferenceFrame);
    add_combo(analysis, QStringLiteral("Drift Correction"), core::kFieldOpticalFlowDriftCorrection,
        {{"off", "Off"}, {"8", "Every 8 Frames"}, {"16", "Every 16 Frames"}, {"32", "Every 32 Frames"}});
    add_combo(analysis, QStringLiteral("Quality"), core::kFieldOpticalFlowQuality,
        {{"fast", "Fast"}, {"balanced", "Balanced"}, {"best", "Best"}});
    add_combo(analysis, QStringLiteral("Resolution"), core::kFieldOpticalFlowResolution,
        {{"low", "Low (256 px)"}, {"medium", "Medium (512 px)"}, {"high", "High (720 px)"}});
    add_number(analysis, QStringLiteral("Smoothness"), core::kFieldOpticalFlowSmoothness);
    // Analysis status stays visible while its settings are folded.
    add_optical_flow_status_row(form, editor_, field->id);
  }
  if (field->kind == vecto::core::FieldKind::path) {
    add_group(form, QStringLiteral("Path"));
    add_reference(form, QStringLiteral("Path"), vecto::core::kFieldPathReference);
    using Output = vecto::core::PathFieldOutput;
    const auto output = field->path_data.output;
    add_combo(form, QStringLiteral("Output"), vecto::core::kFieldPathOutput,
        {{"influence", "Influence"}, {"distance", "Distance"}, {"signed_side", "Signed Left/Right"},
         {"signed_region", "Signed Inside/Outside"}, {"progress", "Progress"}, {"arc_length", "Arc Length"},
         {"tangent", "Tangent"}, {"normal", "Normal"}, {"toward_direction", "Direction to Curve"},
         {"toward_vector", "Vector to Curve"}, {"nearest_position", "Nearest Position"}});
    if (vecto::core::path_field_vector(output)) {
      add_combo(form, QStringLiteral("Component"), vecto::core::kFieldPathComponent,
          {{"whole", "Whole (XY)"}, {"x", "X"}, {"y", "Y"}, {"length", "Length"}, {"angle", "Angle"}});
      add_combo(form, QStringLiteral("Space"), "field.path_data.space", {{"local", "Local"}, {"world", "World"}});
    }
    // Curve data sees the curve as drawn; only Inside/Outside and Influence read Closed.
    if (output == Output::influence || output == Output::signed_region)
      add_check(form, QStringLiteral("Closed"), vecto::core::kFieldPathClosed);
    // A 3D Spline off its plane has no inside for Closed to fill (docs/features/splines-3d.md section 8).
    const auto* spline = field->path_reference
        ? editor_.session.displayed_document().splines_3d.find(*field->path_reference) : nullptr;
    if (output == Output::influence && field->path_closed && spline && !vecto::core::spline_3d_flat(*spline)) {
      auto* note = new QLabel(QStringLiteral("The 3D Spline is not flat, so it has no inside. 3D particles read it "
                                             "as a ring; 2D readers use its flattened curve."), form.parentWidget());
      note->setObjectName(QStringLiteral("PathFieldSplineNote"));
      note->setWordWrap(true);
      form.addRow(note);
    }
    add_numbers(form, {QStringLiteral("Radius"), vecto::core::kFieldPathRadius},
                {QStringLiteral("Offset"), vecto::core::kFieldPathOffset});
    if (output != Output::influence)
      add_number(form, QStringLiteral("Inner Radius"), "field.path_data.inner_radius");
    add_numbers(form, {QStringLiteral("Start"), vecto::core::kFieldPathStart, 100.0, QStringLiteral("%")},
                {QStringLiteral("End"), vecto::core::kFieldPathEnd, 100.0, QStringLiteral("%")});
    if (output != Output::influence)
      add_numbers(form, {QStringLiteral("Input Min"), vecto::core::kFieldPathInputLow},
                  {QStringLiteral("Input Max"), vecto::core::kFieldPathInputHigh});
  } else if (field->kind == vecto::core::FieldKind::noise) add_noise(form);
  else if (field->kind == vecto::core::FieldKind::random)
    add_number(form, QStringLiteral("Seed"), vecto::core::kFieldRandomSeed);
}

void EffectorFieldPropertyControls::add_profile_editor(QVBoxLayout& outer, vecto::core::Uuid owner, QString label,
                        std::string profile_key,
                        const std::vector<vecto::core::SplineProfilePoint>& profile,
                        double minimum_value, double maximum_value) {
  auto* group = new QWidget;
  group->setObjectName(QStringLiteral("ProfileEditor_") +
                       QString::fromStdString(profile_key));
  auto* layout = new QVBoxLayout(group);
  layout->addWidget(new AttributeGroupTitle(label, group));
  const std::string selection_key = owner.text() + "/" + profile_key;
  const auto* shown=core::node_profile(editor_.session.displayed_document(),owner,profile_key);
  std::vector<core::Uuid> targets{owner};
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (id != owner && core::node_profile(editor_.session.displayed_document(), id, profile_key)) targets.push_back(id);
  auto* curve = new SplineProfileEditor(editor_,
      mode_ == Mode::field ? SplineProfileEditor::Owner::field
                           : SplineProfileEditor::Owner::effector,
      owner, profile_key, shown ? *shown : profile, minimum_value,
      maximum_value, profile_selections_[selection_key],
      [this, selection_key](std::vector<vecto::core::Uuid> selection) {
        profile_selections_[selection_key] = std::move(selection);
        profile_keys_.refresh();
       }, committed_, preview_, failed_, group,
       [this, targets, profile_key](const auto& next, bool) { return editor_.fields.set_node_profiles(targets, profile_key, next); });
  curve->setWholeProfileApplyCallback([this, targets, profile_key](const auto& next, bool) {
    return editor_.fields.set_node_profiles(targets, profile_key, next, true);
  });
  refresh_.bind_sampled([this, curve, owner, targets, profile_key] {
    const auto* points = core::node_profile(editor_.session.displayed_document(), owner, profile_key);
    if (!points) return;
    bool compatible = true, mixed = false, endpoints = false;
    auto shared_count = points->size();
    for (const auto& id : targets) {
      const auto* other = core::node_profile(editor_.session.displayed_document(), id, profile_key);
      if (!other) { compatible = false; continue; }
      shared_count = std::min(shared_count, other->size());
      if (other->size() != points->size()) {
        endpoints = mixed = true;
        compatible &= points->size() >= 2 && other->size() >= 2;
        continue;
      }
      for (std::size_t i = 0; i < points->size(); ++i) {
        auto comparison = (*other)[i]; comparison.id = (*points)[i].id;
        mixed |= comparison != (*points)[i];
      }
    }
    curve->setProfile(*points); curve->setEnabled(compatible); curve->setProperty("vectoMixed", mixed);
    curve->setCorrespondingPointCount(shared_count, endpoints);
    curve->setToolTip(!compatible ? QStringLiteral("Selected remaps need authored endpoints for simultaneous editing.") :
        endpoints ? QStringLiteral("Different point counts: endpoints and shared interior ordinals edit/key together; unmatched points stay owner-local. Reset cannot remove animated points.") :
        QStringLiteral("Corresponding points edit together; untouched values stay per owner."));
  });
  const QPointer<SplineProfileEditor> guarded=curve;
  auto provider=[this,owner,targets,profile_key,guarded] {
    std::vector<core::AnimationPropertyAddress> addresses;
    const auto* points=core::node_profile(editor_.session.displayed_document(),owner,profile_key);
    if(!guarded || !guarded->isEnabled() || !points) return addresses;
    for(const auto& id:guarded->selected_point_ids()) {
      const auto found=std::ranges::find(*points,id,&core::SplineProfilePoint::id);
      if(found==points->end()) continue;
      const auto index=static_cast<std::size_t>(found-points->begin());
      for (const auto& target : targets) {
        const auto* other = core::node_profile(editor_.session.displayed_document(), target, profile_key);
        if (!other) return std::vector<core::AnimationPropertyAddress>{};
        const auto corresponding = core::corresponding_profile_index(index, points->size(), other->size());
        if (!corresponding) return std::vector<core::AnimationPropertyAddress>{};
        const auto target_index = *corresponding;
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if(core::profile_animation_field_used(ID,target_index,other->size())) addresses.push_back({target,core::node_profile_property(profile_key,(*other)[target_index].id,ID)});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
      }
    }
    return addresses;
  };
  auto* caption=new QLabel(QStringLiteral("Selected Points"),group);
  caption->setAccessibleName(QStringLiteral("Selected remap points"));
  caption->setBuddy(curve);
  const auto bound=profile_keys_.row(editor_,caption,
      {.animatable=true,.addresses=std::move(provider),.compound=true},committed_,failed_,group);
  bound.key->bindField(curve); layout->addWidget(bound.widget);
  layout->addWidget(curve);
  profile_keys_.refresh();
  outer.addWidget(group);
}

}  // namespace vecto::ui::windows
