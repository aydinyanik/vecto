#include "curvature_effect_controls.hpp"
#include "attribute_group_header.hpp"
#include "control_default_values.hpp"
#include "mixed_value_widgets.hpp"
#include "property_layout.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/effect_commands.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
}

CurvatureEffectControls::CurvatureEffectControls(core::EditorServices& editor, SelectionProvider selected,
    std::function<void()> changed, std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), selected_(std::move(selected)), changed_(std::move(changed)),
      previewed_(std::move(previewed)), failed_(std::move(failed)) {
  setObjectName("CurvatureEffectControls");
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  layout_ = new QVBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(5);
  layout_->setAlignment(Qt::AlignTop);

  // Surface: what the input holds and how its relief is read.
  layout_->addWidget(combo(QStringLiteral("Input"), "curvature.input", &S::input, &P::input,
      core::kCurvatureFxInputLabels));
  auto* source = combo(QStringLiteral("Source Channel"), "curvature.source", &S::source, &P::source,
      core::kNormalMapSourceLabels);
  auto* convention = combo(QStringLiteral("Normal Type"), "curvature.convention", &S::convention, &P::convention,
      core::kCurvatureFxNormalTypeLabels);
  layout_->addWidget(source);
  layout_->addWidget(convention);
  show_for_input(source, core::CurvatureFxInput::height);
  show_for_input(convention, core::CurvatureFxInput::normal);
  auto* depth = number(core::kCurvatureFxParameters[0], 1, {}, 2);
  auto* radius = number(core::kCurvatureFxParameters[1], 1, {}, 2);
  layout_->addWidget(depth);
  layout_->addWidget(radius);
  pair_property_rows(layout_, depth, radius);
  show_for_input(depth, core::CurvatureFxInput::height);
  // Result: which sign shows and how strongly.
  layout_->addWidget(new AttributeGroupTitle(QStringLiteral("Result"), this));
  layout_->addWidget(combo(QStringLiteral("Output"), "curvature.output", &S::output, &P::output,
      core::kCurvatureFxOutputLabels));
  layout_->addWidget(number(core::kCurvatureFxParameters[2], 100, QStringLiteral(" %"), 1));
  hide();
}

CurvatureEffectControls::~CurvatureEffectControls() {
  destroying_ = true;
  if (gesture_ && editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
}

bool CurvatureEffectControls::gestureActive() const { return static_cast<bool>(gesture_); }

void CurvatureEffectControls::setEffect(const core::EffectEntry* effect) {
  if (gesture_.stale()) {
    gesture_.release();
    gesture_start_.clear();
  }
  if (gestureActive() && editor_.session.transaction_active()) return;
  active_ = effect && effect->type == core::EffectType::curvature;
  setVisible(active_);
  if (active_) refresh();
}

auto CurvatureEffectControls::targets() const -> Entries {
  Entries result;
  for (const auto& t : gesture_ ? gesture_.effects() : selected_(core::EffectType::curvature)) {
    if (std::ranges::any_of(result, [&](const auto& value) { return value.selection == t; })) continue;
    const auto* entries = editor_.session.displayed_document().effects.effect_entries(t.definition, t.effect);
    if (!entries) continue;
    const auto found = std::ranges::find(*entries, t.effect, &core::EffectEntry::id);
    if (found != entries->end() && found->type == core::EffectType::curvature) result.push_back({t, found->curvature});
  }
  return result;
}

std::vector<core::AnimationPropertyAddress> CurvatureEffectControls::addresses(std::string_view name) const {
  std::vector<core::AnimationPropertyAddress> result;
  if (!active_) return result;
  for (const auto& t : targets())
    result.push_back({t.selection.definition, core::effect_animation_property(t.selection.effect, name)});
  return result;
}

void CurvatureEffectControls::bind(QWidget* field, const std::string& id) {
  field->setObjectName(QString::fromStdString(id));
  bindings_.leading(editor_, field, {.animatable = true, .addresses = [this, id] { return addresses(id); },
      .property = id}, [this] { refresh(); changed_(); }, failed_, this);
}

core::EffectProperties CurvatureEffectControls::patch(const P& value) {
  core::EffectProperties result;
  result.curvature = value;
  return result;
}

QWidget* CurvatureEffectControls::row(const QString& label, QWidget* field) {
  auto* widget = new QWidget(this);
  auto* layout = new QHBoxLayout(widget);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  auto* caption = new QLabel(label, widget);
  caption->setBuddy(field);
  layout->addWidget(caption);
  layout->addWidget(field, 1);
  return widget;
}

// A row shows while any selected Curvature FX uses the Input it applies to.
void CurvatureEffectControls::show_for_input(QWidget* widget, core::CurvatureFxInput input) {
  updates_.push_back([widget, input](const Entries& entries) {
    widget->setVisible(std::ranges::any_of(entries, [&](const auto& t) { return t.settings.input == input; }));
  });
}

template <class T>
QWidget* CurvatureEffectControls::combo(const QString& label, const char* property, T S::*member,
                                        std::optional<T> P::*edit, std::span<const std::string_view> choices) {
  auto* field = new QComboBox(this);
  for (const auto choice : choices) field->addItem(text(choice));
  field->setAccessibleName(QStringLiteral("Curvature ") + label);
  field->setPlaceholderText(QString(QChar(0x2014)));
  bind(field, property);
  updates_.push_back([field, member](const Entries& entries) {
    const auto first = entries.front().settings.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*member != first; });
    const QSignalBlocker blocker(field);
    field->setProperty("vectoMixed", mixed);
    field->setCurrentIndex(mixed ? -1 : int(first));
  });
  connect(field, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, edit](int value) {
    if (refreshing_ || value < 0) return;
    P p;
    p.*edit = static_cast<T>(value);
    apply(patch(p));
  });
  bind_property_default(field, S{}.*member, [this, edit](T value) {
    P p;
    p.*edit = value;
    apply(patch(p));
  });
  return row(label, field);
}

QWidget* CurvatureEffectControls::number(const core::CurvatureFxParameter& spec, double display_scale,
                                         const QString& suffix, int decimals) {
  const auto label = text(spec.label);
  auto* wrapper = ui::make_numeric_field(label, S{}.*spec.member * display_scale,
      {.accessible_name = QStringLiteral("Curvature ") + label, .minimum = spec.minimum * display_scale,
       .maximum = spec.maximum * display_scale, .decimals = decimals, .step = display_scale > 1 ? 1. : .1,
       .suffix = suffix}, this);
  auto* field = wrapper->editor();
  bind(field, std::string(spec.property));
  updates_.push_back([field, &spec, display_scale](const Entries& entries) {
    const double first = entries.front().settings.*spec.member;
    set_numeric_mixed(*field,
        std::ranges::any_of(entries, [&](const auto& t) { return t.settings.*spec.member != first; }),
        first * display_scale);
  });
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, &spec, display_scale](double value) {
    if (refreshing_) return;
    P p;
    p.*spec.patch = std::clamp(value / display_scale, spec.minimum, spec.maximum);
    stream(patch(p));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  field->setEditingCanceledCallback([this] { gesture_.cancel(); });
  return wrapper;
}

bool CurvatureEffectControls::begin() {
  if (gesture_.stale()) {
    gesture_.release();
    gesture_start_.clear();
  }
  return gesture_.begin_effects("Edit Curvature", [this]() -> const Entries& { return gesture_start_ = targets(); });
}

bool CurvatureEffectControls::stream(const core::EffectProperties& p) {
  if (refreshing_ || !begin() || !gesture_.check(editor_.effects.set_effect_properties(gesture_.effects(), p)))
    return false;
  previewed_();
  return true;
}

void CurvatureEffectControls::apply(const core::EffectProperties& p) {
  if (refreshing_) return;
  if (gesture_) gesture_.commit();
  if (stream(p)) gesture_.commit();
}

void CurvatureEffectControls::finish(const core::ActionResult& result) {
  if (destroying_) return;
  refresh();
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

void CurvatureEffectControls::refresh_values() {
  const auto entries = targets();
  if (entries.empty()) return;
  const bool previous = refreshing_;
  refreshing_ = true;
  for (const auto& update : updates_) update(entries);
  bindings_.refresh();
  refreshing_ = previous;
}

void CurvatureEffectControls::refresh() {
  if (!active_ || gestureActive()) return;
  std::vector<std::string> structure;
  for (const auto& t : targets()) {
    structure.push_back(t.selection.definition.text());
    structure.push_back(t.selection.effect.text());
  }
  if (!refresh_.update(editor_, {}, std::move(structure), true))
    refresh_.bind_sampled([this] { if (!gestureActive()) refresh_values(); });
}
} // namespace vecto::ui::windows
