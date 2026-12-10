#include "inspector_refresh.hpp"
#include "video_timing_controls.hpp"
#include "property_layout.hpp"
#include "vecto/core/property_commands.hpp"

namespace vecto::ui::windows {

VideoTimingControls::VideoTimingControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                    std::function<void(QString)> error)
  : editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)), error_(std::move(error)) {
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0,0,0,0);
  const std::array<QString,3> labels{"Clip Start (s)", "Source In (s)", "Source Out (s; 0 = end)"};
  for (std::size_t i = 0; i < fields_.size(); ++i) {
    const auto& spec = *core::find_property_definition(ids_[i]);
    auto* control = ui::make_numeric_field(labels[i], 0, {.object_name=QString::fromStdString(ids_[i]),
        .minimum=spec.minimum, .maximum=spec.maximum, .decimals=spec.decimals, .step=spec.step}, this);
    auto* field = fields_[i] = control->editor();
    field->setToolTip("Clip placement and source trims (source seconds); also drives any recorded cursor and click overlays. Not keyable.");
    field->setEditingCanceledCallback([this] { if (gesture_) gesture_.cancel(); else refresh(); });
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, i](double value) {
      // Never joins another owner's open edit.
      if (refreshing_ || (!gesture_ && editor_.session.transaction_active()) || !gesture_.begin("Clip Timing") ||
          !gesture_.check(editor_.properties.stream_properties({{ids_[i], value}}))) return;
      refresh(); preview_();
    });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { if (gesture_) gesture_.commit(); else refresh(); });
    layout->addWidget(control);
  }
  // Source In and Out trim the same clip: one row.
  pair_property_rows(layout, fields_[1]->parentWidget(), fields_[2]->parentWidget());
  audio_=new AudioClipControls(editor_,changed_,preview_,error_); layout->addWidget(audio_);
  retime_=new VideoRetimeControls(editor_,changed_,preview_,error_); layout->addWidget(retime_);
}

void VideoTimingControls::refresh() {
  refreshing_ = true;
  constexpr std::array<std::string_view, 1> prefixes{"video."};
  const auto properties = editor_.properties.common_properties({}, prefixes); bool visible{};
  for (std::size_t i = 0; i < fields_.size(); ++i) {
    const auto found = std::ranges::find(properties, ids_[i], &core::PropertyDescriptor::id);
    fields_[i]->parentWidget()->setVisible(found != properties.end());
    if (found == properties.end()) continue;
    visible = true;
    if (!InspectorRefresh::preserve_pending_input(fields_[i], editor_)) set_numeric_mixed(*fields_[i], found->mixed, found->common_value
        ? std::optional{std::get<double>(*found->common_value)} : std::nullopt);
  }
  audio_->refresh(); retime_->refresh(); setVisible(visible); refreshing_ = false;
}

}  // namespace vecto::ui::windows
