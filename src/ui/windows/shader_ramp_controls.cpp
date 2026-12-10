#include "shader_ramp_controls.hpp"

#include "attribute_help.hpp"
#include "compact_appearance_color_control.hpp"
#include "gradient_ramp_control.hpp"
#include "gradient_swatch_link_ui.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/color_commands.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include "../numeric_field.hpp"

#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QVBoxLayout>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

ShaderRampControls::ShaderRampControls(core::EditorServices& editor, Targets targets, std::function<void()> changed,
                                       std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), targets_source_(std::move(targets)), changed_(std::move(changed)),
      failed_(std::move(failed)),
      edit_(editor_, failed_, [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        QTimer::singleShot(0, this, [this] {
          refresh();
          changed_();
        });
      }) {
  setObjectName(QStringLiteral("ShaderRampControls"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(4, 4, 4, 4);
  layout->setAlignment(Qt::AlignTop);
  ramp_ = new GradientRampControl(
      {[this](const core::Uuid& id) {
         selected_ = id;
         refresh();
       },
       [this](double offset, core::Color value) {
         auto next = stops_;
         core::GradientStop stop{core::make_uuid_v7(), offset, value};
         stop.interpolation = core::inserted_stop_interpolation(stops_, offset);
         next.push_back(stop);
         submit(next);
       },
       [this] { return edit_.begin("Edit Gradient Ramp"); },
       [this](const core::Uuid& id, double offset) { move(id, offset); },
       [this](const core::Uuid& id) {
         auto next = stops_;
         std::erase_if(next, [&](const auto& stop) { return stop.id == id; });
         if (!next.empty()) submit(next);
       },
       [this] { edit_.commit(); },
       [this] { edit_.cancel(); },
       [this](const auto& value) { return submit(value); },
       [this](const core::Uuid& id, double midpoint) { shape(id, {}, midpoint); }},
      this, {{{}, 0, {0, 0, 0, 255}}, {{}, 1, {255, 255, 255, 255}}});
  bind_gradient_swatch_copy(editor_, *ramp_);
  ramp_->setObjectName(QStringLiteral("ShaderRampStops"));
  ramp_->setInterpolation(core::BlendColorSpace::linear_srgb);
  bind_attribute_help(ramp_, QStringLiteral("shader.gradient_stops"));
  layout->addWidget(ramp_);
  color_ = new CompactAppearanceColorControl(
      "Stop Color", false,
      {[this] { return edit_.begin("Edit Gradient Ramp Color"); }, [this](core::Color value) { color(value); },
       [this] { edit_.commit(); }, [this] { edit_.cancel(); }, {}},
      this, {255, 255, 255, 255});
  color_->setObjectName(QStringLiteral("ShaderRampColor"));
  color_->setSamplePreview([this](core::Color value) { color(value, true); });
  color_->configureAnimation(editor_, [this] { return addresses("color"); }, changed_, failed_);
  bind_attribute_help(color_, QStringLiteral("shader.gradient_stops.color"));
  layout->addWidget(color_);
  position_ = new ui::ScrubbableDoubleSpinBox(this);
  position_->setObjectName(QStringLiteral("ShaderRampPosition"));
  position_->setFieldLabel("Stop Position");
  position_->setRange(0, 100);
  position_->setDecimals(2);
  position_->setSuffix("%");
  position_->setDefaultValue(0);
  auto* form = new QFormLayout;
  form->setContentsMargins(0, 0, 0, 0);
  form->addRow(QStringLiteral("Position"), position_);
  layout->addLayout(form);
  bindings_.formRow(editor_, *form, position_,
                    {.animatable = true, .addresses = [this] { return addresses("offset"); },
                     .property = "shader.gradient_stops.offset"},
                    changed_, failed_);
  bindings_.leading(editor_, ramp_,
                    {.animatable = true,
                     .addresses =
                         [this] {
                           auto result = addresses("offset");
                           auto colors = addresses("color");
                           result.insert(result.end(), colors.begin(), colors.end());
                           return result;
                         },
                     .property = "shader.gradient_stops",
                     .compound = true},
                    changed_, failed_, this);
  connect(position_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (edit_.begin("Move Gradient Ramp Stop")) move(selected_, value / 100.);
  });
  connect(position_, &QDoubleSpinBox::editingFinished, this, [this] { edit_.commit(); });
  position_->setEditingCanceledCallback([this] { edit_.cancel(); });
  interpolation_ = gradient_stop_interpolation_combo(this);
  interpolation_->setObjectName(QStringLiteral("ShaderRampInterpolation"));
  form->addRow(QStringLiteral("Blend"), interpolation_);
  bind_attribute_help(interpolation_, QStringLiteral("shader.gradient_stops.interpolation"));
  midpoint_ = gradient_stop_midpoint_field(this);
  midpoint_->setObjectName(QStringLiteral("ShaderRampMidpoint"));
  form->addRow(QStringLiteral("Midpoint"), midpoint_);
  bindings_.formRow(editor_, *form, midpoint_,
                    {.animatable = true, .addresses = [this] { return addresses("midpoint"); },
                     .property = "shader.gradient_stops.midpoint"},
                    changed_, failed_);
  connect(interpolation_, &QComboBox::activated, this, [this](int index) {
    if (!edit_.begin("Set Gradient Ramp Stop Interpolation")) return;
    shape(selected_, gradient_stop_interpolation_at(interpolation_, index), {});
    edit_.commit();
  });
  connect(midpoint_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (edit_.begin("Set Gradient Ramp Stop Midpoint")) shape(selected_, {}, value / 100.);
  });
  connect(midpoint_, &QDoubleSpinBox::editingFinished, this, [this] { edit_.commit(); });
  midpoint_->setEditingCanceledCallback([this] { edit_.cancel(); });
}

const std::vector<core::GradientStop>* ShaderRampControls::stops(const Target& target) const {
  const auto* graph = core::node_graph(editor_.session.displayed_document(), target.graph);
  const auto* node = graph ? core::graph_node(*graph, target.node) : nullptr;
  return node && node->kind == core::PropertyGraphNodeKind::shader_gradient_ramp ? &node->gradient_stops : nullptr;
}

std::vector<core::AnimationPropertyAddress> ShaderRampControls::addresses(std::string_view field) const {
  const auto found = std::ranges::find(stops_, selected_, &core::GradientStop::id);
  if (found == stops_.end()) return {};
  const auto index = std::size_t(found - stops_.begin());
  std::vector<core::AnimationPropertyAddress> result;
  for (const auto& target : targets_) {
    const auto* values = stops(target);
    if (!values) return {};
    // Several ramps edit together by stop order (ANIM-014, as profiles).
    const auto mapped = core::corresponding_profile_index(index, stops_.size(), values->size());
    if (!mapped) return {};
    const auto& id = (*values)[*mapped].id;
    result.push_back({target.graph.owner, core::graph_parameter_property(target.graph.tag, target.node,
                                                                         "stop." + id.text() + "." + std::string(field))});
  }
  return result;
}

bool ShaderRampControls::submit(const std::vector<core::GradientStop>& value) {
  const bool active = bool(edit_);
  if (!active && !edit_.begin("Edit Gradient Ramp")) return false;
  bool ok = true;
  for (const auto& target : targets_) {
    const auto* graph = core::node_graph(editor_.session.document(), target.graph);
    if (!graph) {
      ok = false;
      break;
    }
    auto next = *graph;
    const auto node = std::ranges::find(next.nodes, target.node, &core::PropertyGraphNode::id);
    if (node == next.nodes.end()) {
      ok = false;
      break;
    }
    // Other ramps take the same stops; they keep their own stop ids where the counts match.
    auto own = value;
    if (&target != &targets_.front()) {
      for (std::size_t i = 0; i < own.size(); ++i)
        own[i].id = i < node->gradient_stops.size() && own.size() == node->gradient_stops.size() ? node->gradient_stops[i].id
                                                                                                 : core::make_uuid_v7();
    }
    node->gradient_stops = std::move(own);
    ok = edit_.check(editor_.node_graphs.replace_node_graph(target.graph, std::move(next), false));
    if (!ok) break;
  }
  if (ok && !active) edit_.commit();
  return ok;
}

void ShaderRampControls::move(const core::Uuid& id, double offset) {
  auto next = stops_;
  const auto found = std::ranges::find(next, id, &core::GradientStop::id);
  if (found == next.end()) return;
  found->offset = std::clamp(offset, 0.0, 1.0);
  submit(next);
}

void ShaderRampControls::shape(const core::Uuid& id, std::optional<core::GradientStopInterpolation> interpolation,
                               std::optional<double> midpoint) {
  auto next = stops_;
  const auto found = std::ranges::find(next, id, &core::GradientStop::id);
  if (found == next.end()) return;
  if (interpolation) found->interpolation = *interpolation;
  if (midpoint) found->midpoint = std::clamp(*midpoint, core::kGradientMidpointMinimum, core::kGradientMidpointMaximum);
  submit(next);
}

void ShaderRampControls::color(core::Color value, bool rgb_only) {
  std::vector<core::AnimationSample> samples;
  for (const auto& address : addresses("color")) {
    auto next = value;
    if (rgb_only)
      if (const auto shown = core::animation_base_value(editor_.session.displayed_document(), address.owner, address.property))
        next.alpha = std::get<core::Color>(*shown).alpha;
    samples.push_back({{}, address.owner, address.property, next});
  }
  (void)edit_.check(editor_.colors.edit_color_values(samples, "Edit Gradient Ramp Color"));
}

void ShaderRampControls::refresh() {
  if (edit_ && editor_.session.transaction_active()) {
    bindings_.refresh();
    return;
  }
  edit_.release();
  auto targets = targets_source_ ? targets_source_() : std::vector<Target>{};
  std::erase_if(targets, [this](const Target& target) { return !stops(target); });
  const bool same = targets.size() == targets_.size() &&
                    std::equal(targets.begin(), targets.end(), targets_.begin(), [](const Target& a, const Target& b) {
                      return a.node == b.node && a.graph.owner == b.graph.owner && a.graph.tag == b.graph.tag;
                    });
  if (!same) {
    color_->cancelEditing();
    selected_ = {};
  }
  targets_ = std::move(targets);
  setEnabled(!targets_.empty());
  if (targets_.empty()) return;
  stops_ = *stops(targets_.front());
  ramp_->setStops(stops_, selected_);
  selected_ = ramp_->selectedStop();
  const auto colors = addresses("color");
  color_->setEnabled(!colors.empty());
  position_->setEnabled(!colors.empty());
  std::optional<core::Color> first;
  bool mixed = false;
  for (const auto& address : colors)
    if (const auto value = core::animation_base_value(editor_.session.displayed_document(), address.owner, address.property)) {
      const auto shown = std::get<core::Color>(*value);
      if (!first)
        first = shown;
      else
        mixed |= shown != *first;
    }
  if (first) color_->setColor(*first);
  color_->setMixedColor(mixed);
  {
    const QSignalBlocker blocker(position_);
    show_component_numeric_mixed(*position_, editor_.session.displayed_document(), addresses("offset"), 100.);
  }
  show_gradient_stop_shape(interpolation_, midpoint_, stops_, selected_, false);
  bool gradient_mixed = false;
  for (const auto& target : targets_) {
    const auto& other = *stops(target);
    gradient_mixed |= other != stops_ && other.size() != stops_.size();
  }
  ramp_->setMixedValue(gradient_mixed);
  bindings_.refresh();
  InspectorRefresh::refresh_animation(color_);
}

}  // namespace vecto::ui::windows
