#include "focus_blur_effect_controls.hpp"

#include "aperture_preset_combo.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "canvas_image_region.hpp"
#include "fx_source_picker.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "ui_icons.hpp"
#include "../numeric_field_factory.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }

QString suffix_of(std::string_view property) {
  if (property == "focus_blur.focal_length" || property == "focus_blur.sensor_width") return QStringLiteral(" mm");
  if (property == "focus_blur.blur_scale" || property == "focus_blur.blade_curvature" ||
      property == "focus_blur.breathing") {
    return QStringLiteral(" %");
  }
  if (property == "focus_blur.rotation") return QString(QChar(0x00B0));
  if (property == "focus_blur.maximum_blur") return QStringLiteral(" px");
  return {};
}

int decimals_of(std::string_view property) {
  if (property == "focus_blur.blur_scale" || property == "focus_blur.maximum_blur" ||
      property == "focus_blur.blade_curvature" || property == "focus_blur.breathing") {
    return 1;
  }
  if (property == "focus_blur.focus_distance" || property == "focus_blur.reference_distance" ||
      property == "focus_blur.aspect") {
    return 2;
  }
  return 1;
}

}  // namespace

FocusBlurEffectControls::FocusBlurEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("FocusBlurEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);
  const auto row = [this](const QString& label, QWidget* field, QWidget* trailing = nullptr) {
    auto* wrapper = new QWidget(this);
    auto* layout = new QHBoxLayout(wrapper);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(5);
    auto* caption = new QLabel(label, wrapper);
    caption->setBuddy(field);
    layout->addWidget(caption);
    layout->addWidget(field, 1);
    if (trailing) layout->addWidget(trailing);
    layout_->addWidget(wrapper);
  };

  // Depth source: an Image showing a depth pass; empty is Auto.
  auto* source = make_fx_source_picker(editor_, this, "focus_blur.depth_source", "Depth Image",
      &core::EffectProperties::focus_blur_source, [this](const auto& p) { apply(p); }, false);
  source->setLabels(QStringLiteral("Depth Image"), QStringLiteral("Auto"),
                    QStringLiteral("Pick the Image that shows the depth pass"),
                    QStringLiteral("Use Auto: the nearest Image showing a depth pass"));
  bind(source, "focus_blur.depth_source");
  row(QStringLiteral("Depth Image"), source);
  updates_.push_back([source](const Entries& entries) {
    const auto first = entries.front().source;
    source->setReference(first);
    source->setMixed(std::ranges::any_of(entries, [&](const auto& t) { return t.source != first; }));
  });

  const auto combo = [this, &row]<class T>(const QString& label, const char* property,
      T core::FocusBlurSettings::* member, std::optional<T> core::FocusBlurPatch::* patch, const auto& labels) {
    auto* field = new QComboBox(this);
    field->setAccessibleName(label);
    for (const auto entry : labels) field->addItem(text(entry));
    field->setPlaceholderText(QString(QChar(0x2014)));
    bind(field, property);
    updates_.push_back([field, member](const Entries& entries) {
      const auto first = entries.front().settings.*member;
      const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
      const QSignalBlocker block(field);
      field->setProperty("vectoMixed", mixed);
      field->setCurrentIndex(mixed ? -1 : int(first));
    });
    const auto edit = [this, patch](T value) {
      core::EffectProperties p;
      p.focus_blur.emplace().*patch = value;
      apply(p);
    };
    bind_property_default(field, core::FocusBlurSettings{}.*member, edit);
    connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, edit](int i) {
      if (!refreshing_ && i >= 0) edit(static_cast<T>(i));
    });
    row(label, field);
  };
  combo(QStringLiteral("Depth Unit"), "focus_blur.depth_unit", &core::FocusBlurSettings::depth_unit,
        &core::FocusBlurPatch::depth_unit, core::focus_blur_depth_unit_labels);

  // The artwork aperture: its light is the bokeh; empty keeps the iris below.
  const auto add_aperture = [this, &row] {
    auto* source = make_fx_source_picker(editor_, this, "focus_blur.aperture_source", "Aperture",
        &core::EffectProperties::lens_source, [this](const auto& p) { apply(p); }, false);
    source->setLabels(QStringLiteral("Aperture artwork"), QStringLiteral("Iris (no artwork)"),
                      QStringLiteral("Pick the artwork whose light shapes the bokeh"),
                      QStringLiteral("Clear the artwork and use the iris"));
    bind(source, "focus_blur.aperture_source");
    row(QStringLiteral("Aperture"), source);
    updates_.push_back([source](const Entries& entries) {
      const auto first = entries.front().aperture;
      source->setReference(first);
      source->setMixed(std::ranges::any_of(entries, [&](const auto& t) { return t.aperture != first; }));
    });
    auto* presets = ui::make_aperture_preset_combo(this, QStringLiteral("FocusBlurAperturePreset"));
    bind_attribute_help(presets, QStringLiteral("FocusBlurAperturePreset"), {}, QStringLiteral("Aperture Preset"));
    connect(presets, qOverload<int>(&QComboBox::activated), this, [this, presets](int index) {
      if (refreshing_ || index <= 0) return;
      if (gesture_) gesture_.commit();
      const auto result = editor_.effects.set_focus_blur_aperture_preset(selections(), std::size_t(index - 1));
      const QSignalBlocker blocker(presets);
      presets->setCurrentIndex(0);
      if (!result.ok) {
        failed_(QString::fromStdString(result.message));
        return;
      }
      refresh();
      changed_();
    });
    layout_->addWidget(presets);
  };
  // Blades and Curvature shape the iris only.
  const auto iris_only = [this](QWidget* wrapper) {
    updates_.push_back([wrapper](const Entries& entries) {
      wrapper->setEnabled(std::ranges::any_of(entries, [](const auto& t) { return !t.aperture; }));
    });
  };

  const auto add_blades = [this, iris_only] {
    const std::string id(core::kFocusBlurBladesProperty);
    auto* wrapper = ui::make_numeric_field(QStringLiteral("Blades"), core::FocusBlurSettings{}.blades,
        {.accessible_name = QStringLiteral("Depth of Field Blades"), .minimum = 0,
         .maximum = double(core::kFocusBlurMaximumBlades), .decimals = 0, .step = 1}, this);
    auto* field = wrapper->editor();
    field->setToolTip(attribute_tooltip(QStringLiteral("effect.item.") + QString::fromStdString(id)));
    bind(field, id);
    updates_.push_back([field](const Entries& entries) {
      const auto first = entries.front().settings.blades;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.blades != first; }),
          first);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, field](double value) {
      if (refreshing_) return;
      auto blades = std::clamp(int(std::lround(value)), 0, core::kFocusBlurMaximumBlades);
      // One and two blades form no iris: stepping skips them, toward a circle or a triangle.
      if (blades == 1 || blades == 2) {
        const auto entries = targets();
        const int current = entries.empty() ? 0 : entries.front().settings.blades;
        blades = current >= 3 ? 0 : 3;
        const QSignalBlocker blocker(field);
        field->setValue(blades);
      }
      if (!gesture_.begin_effects("Edit Depth of Field", [this]() -> const Entries& { return gesture_start_ = targets(); })) {
        return;
      }
      core::FocusBlurPatch patch;
      patch.blades = blades;
      core::EffectProperties properties;
      properties.focus_blur = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout_->addWidget(wrapper);
    iris_only(wrapper);
  };

  for (const auto& spec : core::kFocusBlurParameters) {
    if (spec.property == "focus_blur.blade_curvature") {
      add_aperture();
      add_blades();
    }
    const auto label = text(spec.label);
    const std::string id(spec.property);
    auto* wrapper = ui::make_numeric_field(label, core::FocusBlurSettings{}.*spec.member * spec.display_scale,
        {.accessible_name = QStringLiteral("Depth of Field ") + label,
         .minimum = spec.minimum * spec.display_scale, .maximum = spec.maximum * spec.display_scale,
         .decimals = decimals_of(spec.property), .step = spec.scrub_step, .suffix = suffix_of(spec.property)}, this);
    if (spec.property == "focus_blur.blade_curvature") iris_only(wrapper);
    auto* field = wrapper->editor();
    field->setToolTip(attribute_tooltip(QStringLiteral("effect.item.") + QString::fromStdString(id)));
    bind(field, id);
    updates_.push_back([field, spec](const Entries& entries) {
      const double first = entries.front().settings.*spec.member;
      set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
          first * spec.display_scale);
    });
    connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, spec](double value) {
      if (refreshing_ || !gesture_.begin_effects("Edit Depth of Field",
          [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
      core::FocusBlurPatch patch;
      patch.*spec.patch = value / spec.display_scale;
      core::EffectProperties properties;
      properties.focus_blur = patch;
      if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
    field->setEditingCanceledCallback([this] { gesture_.cancel(); });
    if (spec.property == "focus_blur.focus_distance") {
      // The focus pipette sits beside Focus Distance, the value it sets.
      pipette_ = new QToolButton(this);
      pipette_->setObjectName(QStringLiteral("focus_blur.focus_pipette"));
      pipette_->setAccessibleName(QStringLiteral("Focus pipette"));
      set_icon_button(pipette_, u"pipette", attribute_tooltip(QStringLiteral("effect.item.focus_blur.focus_pipette")), {16, 16});
      bind_attribute_help(pipette_, QStringLiteral("effect.item.focus_blur.focus_pipette"));
      pipette_->installEventFilter(this);
      TabletInput::enable_mouse_capture(*pipette_);
      auto* line = new QWidget(this);
      auto* layout = new QHBoxLayout(line);
      layout->setContentsMargins(0, 0, 0, 0);
      layout->setSpacing(5);
      layout->addWidget(wrapper, 1);
      layout->addWidget(pipette_);
      layout_->addWidget(line);
    } else {
      layout_->addWidget(wrapper);
    }
  }

  combo(QStringLiteral("Breathing Edges"), "focus_blur.breathing_edge", &core::FocusBlurSettings::breathing_edge,
        &core::FocusBlurPatch::breathing_edge, core::focus_blur_breathing_edge_labels);
  combo(QStringLiteral("View"), "focus_blur.view", &core::FocusBlurSettings::view, &core::FocusBlurPatch::view,
        core::focus_blur_view_labels);
  hide();
}

FocusBlurEffectControls::~FocusBlurEffectControls() {
  destroying_ = true;
  if (sampling_) show_canvas_probe_label(this, std::nullopt);
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool FocusBlurEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void FocusBlurEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::focus_blur;
  setVisible(active_);
  if (active_) refresh();
}

auto FocusBlurEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::focus_blur)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::focus_blur)
      result.push_back({t, found->focus_blur, found->focus_blur_source, found->lens_source});
  }
  return result;
}

std::vector<core::EffectSelection> FocusBlurEffectControls::selections() const {
  std::vector<core::EffectSelection> result;
  for (const auto& target : targets()) result.push_back(target.selection);
  return result;
}

std::vector<core::AnimationPropertyAddress> FocusBlurEffectControls::addresses(std::string_view property) const {
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, property)});
  return result;
}

void FocusBlurEffectControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(QString::fromStdString(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, property] { return addresses(property); },
      .property = property}, [this] { refresh(); changed_(); }, failed_, this);
  bind_attribute_help(field, QStringLiteral("effect.item.") + QString::fromStdString(property));
}

void FocusBlurEffectControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Depth of Field", [this]() -> const Entries& { return gesture_start_ = targets(); }))
    return;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}

void FocusBlurEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void FocusBlurEffectControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
}

void FocusBlurEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  refreshing_ = true;
  std::vector<std::string> structure;
  for (const auto& t : targets()) {
    structure.push_back(t.selection.definition.text());
    structure.push_back(t.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled([this] { refresh_values(); });
  refreshing_ = false;
}

void FocusBlurEffectControls::probe(QPoint global) {
  const auto point = canvas_point_at(this, global);
  const auto effects = selections();
  const auto depth = point && !effects.empty() ? editor_.effects.focus_blur_depth_at(effects.front(), *point) : std::nullopt;
  if (!point || !depth) {
    show_canvas_probe_label(this, std::nullopt);
    return;
  }
  show_canvas_probe_label(this, point, QStringLiteral("Focus %1").arg(*depth, 0, 'f', 2));
}

void FocusBlurEffectControls::end_pipette(bool commit, QPoint global) {
  if (!sampling_) return;
  sampling_ = false;
  armed_ = false;
  pipette_->releaseMouse();
  pipette_->releaseKeyboard();
  pipette_->setDown(false);
  show_canvas_probe_label(this, std::nullopt);
  if (!commit) return;
  const auto point = canvas_point_at(this, global);
  if (!point) return;
  finish(editor_.effects.focus_blur_focus_at(selections(), *point));
}

bool FocusBlurEffectControls::eventFilter(QObject* watched, QEvent* event) {
  if (watched != pipette_) return QWidget::eventFilter(watched, event);
  switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: {
      auto* mouse = static_cast<QMouseEvent*>(event);
      const auto global = mouse->globalPosition().toPoint();
      if (armed_) {
        // Armed by a click: this press picks, or cancels on the pipette itself.
        const bool on_button = pipette_->rect().contains(pipette_->mapFromGlobal(global));
        swallow_release_ = true;
        end_pipette(mouse->button() == Qt::LeftButton && !on_button, global);
        return true;
      }
      if (mouse->button() != Qt::LeftButton || !pipette_->isEnabled() || event->type() != QEvent::MouseButtonPress) {
        return false;
      }
      sampling_ = true;
      pipette_->setDown(true);
      pipette_->grabMouse(system_cursor(Qt::CrossCursor));
      pipette_->grabKeyboard();
      probe(global);
      return true;
    }
    case QEvent::MouseMove:
      if (!sampling_) return false;
      probe(static_cast<QMouseEvent*>(event)->globalPosition().toPoint());
      return true;
    case QEvent::MouseButtonRelease: {
      if (swallow_release_) {
        swallow_release_ = false;
        return true;
      }
      if (!sampling_) return false;
      const auto global = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
      if (!armed_ && pipette_->rect().contains(pipette_->mapFromGlobal(global))) {
        // A click on the pipette: stay armed until the next click on the canvas.
        armed_ = true;
        return true;
      }
      end_pipette(true, global);
      return true;
    }
    case QEvent::KeyPress:
      if (sampling_ && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        end_pipette(false, {});
        return true;
      }
      return false;
    default:
      return false;
  }
}
}  // namespace vecto::ui::windows
