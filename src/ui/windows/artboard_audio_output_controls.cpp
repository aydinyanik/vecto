#include "inspector_refresh.hpp"
#include "artboard_audio_output_controls.hpp"
#include "attribute_group_header.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
ArtboardAudioOutputControls::ArtboardAudioOutputControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName("artboardAudioOutput");
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  limiter_ = new MixedStateCheckBox("Limiter", this, true);
  limiter_->setObjectName("artboard.audio.limiter");
  limiter_->setToolTip("Keep the final mix below the Ceiling. Sound below the Ceiling passes unchanged.");
  (void)bindings_.leading(editor_, limiter_, {.animatable=true,
      .addresses=[this] { return addresses("artboard.audio.limiter"); }}, changed_, failed_, this);
  connect(limiter_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (state != Qt::PartiallyChecked) submit("artboard.audio.limiter", state == Qt::Checked, true);
  });
  layout->addWidget(limiter_);
  auto* row = ui::make_numeric_field("Ceiling", -1., {.object_name="artboard.audio.ceiling", .minimum=-24., .maximum=0.,
      .decimals=1, .step=.1, .suffix=" dB"}, this);
  auto* ceiling = row->editor();
  ceiling->setToolTip("Highest level the final mix may reach (true peak).");
  (void)bindings_.leading(editor_, ceiling, {.animatable=true,
      .addresses=[this] { return addresses("artboard.audio.ceiling"); }}, changed_, failed_, this);
  connect(ceiling, &QDoubleSpinBox::valueChanged, this, [this](double value) { submit("artboard.audio.ceiling", value, false); });
  connect(ceiling, &QDoubleSpinBox::editingFinished, this, [this] { if (gesture_) gesture_.commit(); });
  ceiling->setEditingCanceledCallback([this] { gesture_.cancel(); });
  layout->addWidget(row);
  sample_ = [this, ceiling] {
    if (!InspectorRefresh::preserve_pending_input(ceiling, editor_)) show_component_numeric_mixed(*ceiling, editor_.session.displayed_document(), addresses("artboard.audio.ceiling"));
    std::optional<bool> common; bool mixed{};
    for (const auto& address : addresses("artboard.audio.limiter")) {
      const auto binding = core::bind_authored_property(address.property);
      const auto value = binding.property ? binding.property->read(binding, editor_.session.displayed_document(), address.owner)
                                          : std::nullopt;
      if (!value) continue;
      if (common && *common != std::get<bool>(*value)) mixed = true;
      common = std::get<bool>(*value);
    }
    const QSignalBlocker blocker(limiter_);
    limiter_->setCheckState(mixed || !common ? Qt::PartiallyChecked : *common ? Qt::Checked : Qt::Unchecked);
  };
}

std::vector<core::AnimationPropertyAddress> ArtboardAudioOutputControls::addresses(std::string_view property) const {
  const auto board = editor_.session.active_artboard_id();
  if (board.empty()) return {};
  return {{board, std::string(property)}};
}

void ArtboardAudioOutputControls::submit(std::string_view property, const core::AnimationValue& value, bool finish) {
  if ((!gesture_ && editor_.session.transaction_active()) || !gesture_.begin("Edit Audio Output") ||
      !gesture_.check(editor_.artboards.edit_audio_output(addresses(property), value, true))) return;
  if (finish) gesture_.commit();
}

void ArtboardAudioOutputControls::refresh() {
  std::vector<std::string> structure{editor_.session.active_artboard_id().text()};
  // A new artboard or session clears the refresh bindings; rebinding samples the values once.
  if (!refresh_.update(editor_, {}, std::move(structure), true)) refresh_.bind_sampled(sample_);
  bindings_.refresh();
}
}  // namespace vecto::ui::windows
