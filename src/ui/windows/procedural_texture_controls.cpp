#include "procedural_texture_controls.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "fx_source_picker.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), qsizetype(value.size()));
}
}

ProceduralTextureControls::ProceduralTextureControls(core::EffectType type, core::EditorServices& editor,
    SelectionProvider selected, std::function<void()> changed, std::function<void()> previewed,
    std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), type_(type), editor_(editor), selected_(std::move(selected)),
      changed_(std::move(changed)), previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName(type == core::EffectType::slope_blur ? "SlopeBlurControls" : "TextureBlendControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);
  const auto source_property = std::string(core::texture_source_property(type));
  auto* source = make_fx_source_picker(editor_, this, text(source_property), "Image / Artwork / FX Branch",
      &core::EffectProperties::texture_source, [this](const auto& patch) { apply(patch); });
  bind(source, source_property);
  row(type == core::EffectType::slope_blur ? "Slope Source" : "Detail Source", source);
  updates_.push_back([source](const Entries& entries) {
    const auto first = entries.front().source;
    source->setReference(first);
    source->setMixed(std::ranges::any_of(entries, [&](const auto& entry) { return entry.source != first; }));
  });

  const auto choice = [this](const char* label, const char* property, auto initial,
      auto read, auto patch, const auto& labels) {
    using Value = decltype(initial);
    auto* field = new QComboBox(this);
    field->setAccessibleName(label);
    for (auto label_text : labels) field->addItem(text(label_text));
    field->setPlaceholderText(QString(QChar(0x2014)));
    bind(field, property);
    updates_.push_back([field, read](const Entries& entries) {
      const auto first = read(entries.front());
      const bool mixed = std::ranges::any_of(entries, [&](const auto& entry) { return read(entry) != first; });
      const QSignalBlocker block(field);
      field->setProperty("vectoMixed", mixed);
      field->setCurrentIndex(mixed ? -1 : int(first));
    });
    const auto edit = [this, patch](Value value) {
      core::EffectProperties properties;
      patch(properties, value);
      apply(properties);
    };
    bind_property_default(field, initial, edit);
    connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, edit](int index) {
      if (!refreshing_ && index >= 0) edit(static_cast<Value>(index));
    });
    return row(label, field);
  };

  if (type == core::EffectType::slope_blur) {
    constexpr std::array<std::string_view, 3> modes{"Blur", "Min (Erode)", "Max (Dilate)"};
    choice("Mode", "slope_blur.mode", core::SlopeBlurSettings{}.mode,
        [](const Target& entry) { return entry.slope.mode; },
        [](auto& patch, auto value) { patch.slope_blur.emplace().mode = value; }, modes);
    constexpr std::array<std::string_view, 4> edges{"Transparent", "Clamp", "Repeat", "Mirror"};
    choice("Edges", "slope_blur.edge", core::SlopeBlurSettings{}.edge,
        [](const Target& entry) { return entry.slope.edge; },
        [](auto& patch, auto value) { patch.slope_blur.emplace().edge = value; }, edges);
    for (const auto& spec : core::kSlopeBlurParameters) {
      numeric(spec.property, spec.label, core::SlopeBlurSettings{}.*spec.member,
          spec.minimum, spec.maximum, spec.display_scale, 1,
          [spec](const Target& entry) { return entry.slope.*spec.member; },
          [spec](auto& properties, double value) { properties.slope_blur.emplace().*spec.patch = value; });
    }
    numeric("slope_blur.samples", "Samples", core::SlopeBlurSettings{}.samples, 1, 32, 1, 0,
        [](const Target& entry) { return entry.slope.samples; },
        [](auto& properties, double value) { properties.slope_blur.emplace().samples = int(value); });
  } else {
    constexpr std::array<std::string_view, 2> modes{"Height", "Normal"};
    choice("Mode", "texture_blend.mode", core::TextureBlendSettings{}.mode,
        [](const Target& entry) { return entry.blend.mode; },
        [](auto& patch, auto value) { patch.texture_blend.emplace().mode = value; }, modes);
    constexpr std::array<std::string_view, 15> operations{"Height Aware", "Normal / Mix", "Max", "Min",
        "Multiply", "Divide", "Add", "Subtract", "Power", "Screen", "Overlay", "Soft Light",
        "Hard Light", "Difference", "Exclusion"};
    height_controls_.push_back(choice("Operation", "texture_blend.operation", core::TextureBlendSettings{}.operation,
        [](const Target& entry) { return entry.blend.operation; },
        [](auto& patch, auto value) { patch.texture_blend.emplace().operation = value; }, operations));
    constexpr std::array<std::string_view, 2> conventions{"OpenGL", "DirectX"};
    normal_controls_.push_back(choice("Normal Format", "texture_blend.convention", core::TextureBlendSettings{}.convention,
        [](const Target& entry) { return entry.blend.convention; },
        [](auto& patch, auto value) { patch.texture_blend.emplace().convention = value; }, conventions));
    for (const auto& spec : core::kTextureBlendParameters) {
      auto* control = numeric(spec.property, spec.label, core::TextureBlendSettings{}.*spec.member,
          spec.minimum, spec.maximum, spec.display_scale, 1,
          [spec](const Target& entry) { return entry.blend.*spec.member; },
          [spec](auto& properties, double value) { properties.texture_blend.emplace().*spec.patch = value; });
      if (spec.property == "texture_blend.height_offset" || spec.property == "texture_blend.softness") {
        height_controls_.push_back(control);
        if (spec.property == "texture_blend.softness") softness_ = control;
      } else if (spec.property != "texture_blend.amount") {
        normal_controls_.push_back(control);
      }
    }
  }
  hide();
}

QWidget* ProceduralTextureControls::row(const QString& label, QWidget* field) {
  auto* wrapper = new QWidget(this);
  auto* layout = new QHBoxLayout(wrapper);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  auto* caption = new QLabel(label, wrapper);
  caption->setBuddy(field);
  layout->addWidget(caption);
  layout->addWidget(field, 1);
  layout_->addWidget(wrapper);
  return wrapper;
}

QWidget* ProceduralTextureControls::numeric(std::string_view property, std::string_view label, double initial,
    double minimum, double maximum, double display_scale, int decimals,
    std::function<double(const Target&)> read, std::function<void(core::EffectProperties&, double)> patch) {
  auto* wrapper = ui::make_numeric_field(text(label), initial * display_scale,
      {.accessible_name = text(core::effect_type_display_name(type_)) + " " + text(label),
       .minimum = minimum * display_scale, .maximum = maximum * display_scale,
       .decimals = decimals, .step = 1,
       .suffix = display_scale == 100 ? QStringLiteral(" %") : QString{}}, this);
  auto* field = wrapper->editor();
  bind(field, std::string(property));
  updates_.push_back([field, read, display_scale](const Entries& entries) {
    const double first = read(entries.front());
    set_numeric_mixed(*field, std::ranges::any_of(entries, [&](const auto& entry) { return read(entry) != first; }),
        first * display_scale);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, patch, display_scale](double value) {
    if (refreshing_ || !gesture_.begin_effects("Edit Procedural Texture",
        [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
    core::EffectProperties properties;
    patch(properties, value / display_scale);
    if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) previewed_();
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  layout_->addWidget(wrapper);
  return wrapper;
}

ProceduralTextureControls::~ProceduralTextureControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool ProceduralTextureControls::gestureActive() const {
  return static_cast<bool>(gesture_);
}

void ProceduralTextureControls::setEffect(const core::EffectEntry* effect) {
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == type_;
  setVisible(active_);
  if (active_) refresh();
}

auto ProceduralTextureControls::targets() const -> Entries {
  Entries result;
  for (const auto& target : gesture_ ? gesture_.effects() : selected_(type_)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == target; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(target.definition, target.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, target.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == type_) {
      result.push_back({target, found->slope_blur, found->texture_blend, found->texture_source});
    }
  }
  return result;
}

void ProceduralTextureControls::bind(QWidget* field, const std::string& property) {
  field->setObjectName(text(property));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, property] {
    std::vector<core::AnimationPropertyAddress> addresses;
    for (const auto& target : targets()) {
      addresses.push_back({target.selection.definition, core::effect_animation_property(target.selection.effect, property)});
    }
    return addresses;
  }, .property = property}, [this] { refresh(); changed_(); }, failed_, this);
  bind_attribute_help(field, QStringLiteral("effect.item.") + text(property));
}

void ProceduralTextureControls::apply(const core::EffectProperties& properties) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (!gesture_.begin_effects("Edit Procedural Texture", [this]() -> const Entries& { return gesture_start_ = targets(); })) return;
  if (gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), properties))) gesture_.commit();
}

void ProceduralTextureControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void ProceduralTextureControls::refresh_values() {
  if (gestureActive()) return;
  const auto entries = targets();
  if (entries.empty()) return;
  refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  const bool height = std::ranges::any_of(entries, [](const auto& entry) { return entry.blend.mode == core::TextureBlendMode::height; });
  const bool normal = std::ranges::any_of(entries, [](const auto& entry) { return entry.blend.mode == core::TextureBlendMode::normal; });
  for (auto* control : height_controls_) control->setVisible(height);
  for (auto* control : normal_controls_) control->setVisible(normal);
  if (softness_) {
    softness_->setVisible(height && std::ranges::any_of(entries, [](const auto& entry) {
      return entry.blend.mode == core::TextureBlendMode::height && entry.blend.operation == core::HeightBlendOperation::height;
    }));
  }
  bindings_.refresh();
  refreshing_ = false;
}

void ProceduralTextureControls::refresh() {
  if (!active_ || gestureActive()) return;
  std::vector<std::string> structure;
  for (const auto& target : targets()) {
    structure.push_back(target.selection.definition.text());
    structure.push_back(target.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true)) {
    refresh_.bind_sampled([this] { refresh_values(); });
  }
}

} // namespace vecto::ui::windows
