#include "swatch_gradient_editor.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include "../numeric_field.hpp"
#include "component_animation_controls.hpp"
#include "swatch_link_ui.hpp"

#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {

GradientSwatchEditor::GradientSwatchEditor(core::EditorServices& editor, core::Uuid swatch, std::function<void()> changed,
                                           std::function<void(QString)> failed, QWidget* parent)
  : QFrame(parent, Qt::Tool | Qt::FramelessWindowHint), editor_(editor), swatch_(std::move(swatch)),
    changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("GradientSwatchEditor"));
  setAttribute(Qt::WA_DeleteOnClose);
  setStyleSheet(QStringLiteral("#GradientSwatchEditor{background:#22251F;border:1px solid #3A3A3A;border-radius:7px;}"));
  setMinimumWidth(300);
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(12, 10, 12, 12); root->setSpacing(8);
  title_ = new QLabel(this);
  title_->setObjectName(QStringLiteral("GradientSwatchEditorTitle"));
  root->addWidget(title_);
  ramp_ = new GradientRampControl({
      .selected = [this](const core::Uuid& id) { selected_ = id; refresh_details(); },
      .inserted = [this](double offset, core::Color color) {
        auto stops = base_stops();
        core::GradientStop stop{{}, offset, color};
        stop.interpolation = core::inserted_stop_interpolation(stops, offset);
        stops.push_back(std::move(stop));
        edit_stops(std::move(stops), "Add Gradient Swatch Stop");
      },
      .begin_move = [this] { return begin(); },
      .preview_move = [this](const core::Uuid& id, double offset) {
        auto stops = base_stops();
        for (auto& stop : stops) if (stop.id == id) stop.offset = offset;
        edit_stops(std::move(stops), "Move Gradient Swatch Stop");
      },
      .removed = [this](const core::Uuid& id) {
        auto stops = base_stops();
        if (stops.size() <= 2) { cancel(); return; }
        std::erase_if(stops, [&](const core::GradientStop& stop) { return stop.id == id; });
        edit_stops(std::move(stops), "Delete Gradient Swatch Stop");
      },
      .finish_move = [this] { finish(); },
      .cancel_move = [this] { cancel(); },
      .changed = [this](const std::vector<core::GradientStop>& value) {
        edit_stops(value, "Edit Gradient Swatch");
        return true;
      },
      .preview_midpoint = [this](const core::Uuid& id, double midpoint) {
        auto stops = base_stops();
        for (auto& stop : stops) if (stop.id == id) stop.midpoint = midpoint;
        edit_stops(std::move(stops), "Set Gradient Swatch Stop Midpoint");
      }}, this);
  ramp_->setObjectName(QStringLiteral("GradientSwatchRamp"));
  root->addWidget(ramp_);

  auto* color_row = new QHBoxLayout; color_row->setSpacing(7);
  color_ = new CompactAppearanceColorControl(QStringLiteral("GradientSwatchStop"), false,
      {[this] { return begin(); },
       [this](core::Color color) {
         if (!selected_.text().empty()) report(editor_.swatches.edit_swatch_stop_color(swatch_, selected_, color));
       },
       [this] { finish(); }, [this] { cancel(); }, {}}, this);
  color_->setObjectName(QStringLiteral("GradientSwatchStopColor"));
  color_->setDefaultValue(core::GradientStop{}.color);
  // Stop color keys, Auto Key, field feedback and color-swatch links on stops.
  color_->configureAnimation(editor_, [this] { return stop_addresses("color"); },
                             [this] { if (changed_) changed_(); refresh(); }, failed_);
  auto* color_key = component_key(editor_, QStringLiteral("Swatch Stop Color"),
      [this] { return stop_addresses("color"); }, [this] { if (changed_) changed_(); refresh(); }, failed_, this, color_);
  color_row->addWidget(color_key); color_row->addWidget(color_, 1);
  root->addLayout(color_row);

  auto* location_row = new QHBoxLayout; location_row->setSpacing(7);
  location_ = new ui::ScrubbableDoubleSpinBox(this);
  location_->setObjectName(QStringLiteral("GradientSwatchStopLocation"));
  location_->setRange(0.0, 100.0); location_->setDecimals(2);
  location_->setSuffix(QStringLiteral("%")); location_->setFieldLabel(QStringLiteral("Location"));
  auto* location_key = component_key(editor_, QStringLiteral("Swatch Stop Location"),
      [this] { return stop_addresses("offset"); }, [this] { if (changed_) changed_(); refresh(); }, failed_, this,
      location_);
  location_row->addWidget(location_key); location_row->addWidget(location_, 1);
  root->addLayout(location_row);
  auto* shape_row = new QHBoxLayout; shape_row->setSpacing(7);
  interpolation_ = gradient_stop_interpolation_combo(this);
  interpolation_->setObjectName(QStringLiteral("GradientSwatchStopInterpolation"));
  midpoint_ = gradient_stop_midpoint_field(this);
  midpoint_->setObjectName(QStringLiteral("GradientSwatchStopMidpoint"));
  auto* interpolation_key = component_key(editor_, QStringLiteral("Swatch Stop Interpolation"),
      [this] { return stop_addresses("interpolation"); }, [this] { if (changed_) changed_(); refresh(); }, failed_,
      this, interpolation_);
  auto* midpoint_key = component_key(editor_, QStringLiteral("Swatch Stop Midpoint"),
      [this] { return stop_addresses("midpoint"); }, [this] { if (changed_) changed_(); refresh(); }, failed_,
      this, midpoint_);
  shape_row->addWidget(interpolation_key); shape_row->addWidget(interpolation_, 1);
  shape_row->addWidget(midpoint_key); shape_row->addWidget(midpoint_, 1);
  root->addLayout(shape_row);
  keys_ = {color_key, location_key, interpolation_key, midpoint_key};
  connect(interpolation_, &QComboBox::activated, this, [this](int index) {
    if (refreshing_ || selected_.text().empty() || editor_.session.transaction_active()) return;
    auto stops = base_stops();
    for (auto& stop : stops)
      if (stop.id == selected_) stop.interpolation = gradient_stop_interpolation_at(interpolation_, index);
    edit_stops(std::move(stops), "Set Gradient Swatch Stop Interpolation");
  });
  connect(midpoint_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_ || selected_.text().empty() || !begin()) return;
    auto stops = base_stops();
    for (auto& stop : stops)
      if (stop.id == selected_)
        stop.midpoint = std::clamp(value / 100.0, core::kGradientMidpointMinimum, core::kGradientMidpointMaximum);
    edit_stops(std::move(stops), "Set Gradient Swatch Stop Midpoint");
  });
  connect(midpoint_, &QDoubleSpinBox::editingFinished, this, [this] { finish(); });
  midpoint_->setEditingCanceledCallback([this] { cancel(); });
  connect(location_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
    if (refreshing_ || selected_.text().empty() || !begin()) return;
    auto stops = base_stops();
    for (auto& stop : stops) if (stop.id == selected_) stop.offset = std::clamp(value / 100.0, 0.0, 1.0);
    edit_stops(std::move(stops), "Move Gradient Swatch Stop");
  });
  connect(location_, &QDoubleSpinBox::editingFinished, this, [this] { finish(); });
  location_->setEditingCanceledCallback([this] { cancel(); });
  refresh();
}

GradientSwatchEditor::~GradientSwatchEditor() {
  color_->cancelEditing();
  if (own_transaction_) (void)editor_.session.cancel_transaction();
}

std::vector<core::GradientStop> GradientSwatchEditor::base_stops() const {
  const auto* swatch = editor_.session.document().swatches.find_swatch(swatch_);
  return swatch ? swatch->stops : std::vector<core::GradientStop>{};
}

std::vector<core::AnimationPropertyAddress> GradientSwatchEditor::stop_addresses(std::string_view field) const {
  if (selected_.text().empty()) return {};
  return {{swatch_, core::swatch_stop_property(selected_, field)}};
}

bool GradientSwatchEditor::begin() {
  if (own_transaction_) return true;
  if (editor_.session.transaction_active()) return false;
  own_transaction_ = editor_.swatches.begin_swatch_edit({swatch_}).ok;
  return own_transaction_;
}

void GradientSwatchEditor::finish() {
  if (!own_transaction_) return;
  own_transaction_ = false;
  report(editor_.session.commit_transaction());
}

void GradientSwatchEditor::cancel() {
  if (!own_transaction_) return;
  own_transaction_ = false;
  (void)editor_.session.cancel_transaction();
  if (changed_) changed_();
  refresh();
}

void GradientSwatchEditor::report(const core::ActionResult& result) {
  if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
  if (changed_) changed_();
  refresh();
}

void GradientSwatchEditor::edit_stops(std::vector<core::GradientStop> stops, const char* label) {
  report(editor_.swatches.edit_swatch_stops(swatch_, std::move(stops), label));
}

void GradientSwatchEditor::refresh() {
  const auto* swatch = editor_.session.document().swatches.find_swatch(swatch_);
  if (!swatch || swatch->kind != core::SwatchKind::gradient) { close(); return; }
  refreshing_ = true;
  title_->setText(QStringLiteral("%1 · edits affect %2 uses").arg(swatch_display_name(*swatch))
                      .arg(core::swatch_use_count(editor_.session.document(), swatch_)));
  const auto stops = core::sampled_gradient_swatch_stops(editor_.session.document(), swatch_, editor_.timeline.current_frame())
                         .value_or(swatch->stops);
  if (std::ranges::find(stops, selected_, &core::GradientStop::id) == stops.end())
    selected_ = stops.empty() ? core::Uuid{} : stops.front().id;
  ramp_->setStops(stops, selected_.text().empty() ? std::nullopt : std::optional{selected_});
  refreshing_ = false;
  refresh_details();
}

void GradientSwatchEditor::refresh_details() {
  const auto stops = core::sampled_gradient_swatch_stops(editor_.session.document(), swatch_, editor_.timeline.current_frame());
  if (!stops) return;
  refreshing_ = true;
  if (const auto found = std::ranges::find(*stops, selected_, &core::GradientStop::id); found != stops->end()) {
    color_->setColor(found->color);
    location_->setValue(found->offset * 100.0);
  }
  show_gradient_stop_shape(interpolation_, midpoint_, *stops, selected_);
  for (auto* key : keys_) key->refresh();
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
