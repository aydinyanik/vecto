#include "inspector_refresh.hpp"
#include "video_retime_controls.hpp"
#include "vecto/core/editorial_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "mixed_value_widgets.hpp"
#include <QtWidgets/QLabel>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), int(value.size())); }
} // namespace

VideoRetimeControls::VideoRetimeControls(core::EditorServices& editor, std::function<void()> changed, std::function<void()> preview,
                                         std::function<void(QString)> error)
  : editor_(editor), changed_(std::move(changed)), preview_(std::move(preview)), error_(std::move(error)) {
  setObjectName("VideoRetimeProperties");
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0);
  auto* title = new QLabel("Retime", this); title->setObjectName("SectionTitle"); layout->addWidget(title);
  const core::VideoRetime defaults;
  const auto add_choice = [&](std::size_t i) {
    const auto& spec = core::kVideoRetimeChoices[i]; const std::string id(spec.id);
    auto* box = new QWidget(this);
    auto* rows = new QVBoxLayout(box); rows->setContentsMargins(0, 0, 0, 0); rows->setSpacing(2);
    auto* combo = choices_[i] = new QComboBox(box);
    combo->setObjectName(QString::fromStdString(id)); combo->setAccessibleName(text(spec.label));
combo->setPlaceholderText(QStringLiteral("—"));
    for (std::size_t n = 0; n < spec.count; ++n) combo->addItem(text(spec.names[n]));
    bind_property_default(combo, std::string(spec.names[core::video_retime_choice_index(defaults, spec.id)]),
        [this, id](std::string value) { submit(id, std::move(value), true); });
    rows->addWidget(bindings_.label(editor_, combo, text(spec.label), {.animatable=true, .property=id}, changed_, error_, box));
    rows->addWidget(combo);
    connect(combo, &QComboBox::currentIndexChanged, this, [this, i](int index) {
      const auto& choice = core::kVideoRetimeChoices[i];
      if (i == 0 && index >= 0 && !refreshing_ && !keyed_mode()) {
        // Unkeyed mode switches add the Time Remap identity curve in the same undo step.
        const auto result = editor_.editorial.set_video_retime_mode(static_cast<core::VideoRetimeMode>(index));
        if (!result.ok) error_(QString::fromStdString(result.message));
        changed_(); refresh(); return;
      }
      if (index >= 0 && std::size_t(index) < choice.count) submit(std::string(choice.id), std::string(choice.names[std::size_t(index)]), true);
    });
    layout->addWidget(box);
  };
  const auto add_number = [&](std::size_t i) {
    const auto& spec = core::kVideoRetimeNumbers[i]; const std::string id(spec.id);
    auto* field = ui::make_numeric_field(text(spec.label), defaults.*spec.member, {.object_name=QString::fromStdString(id),
        .minimum=spec.low, .maximum=spec.high, .decimals=spec.integer ? 0 : 2, .step=spec.step}, this);
    auto* number = numbers_[i] = field->editor();
    (void)bindings_.leading(editor_, number, {.animatable=true, .property=id}, changed_, error_, this);
    connect(number, &QDoubleSpinBox::valueChanged, this, [this, id](double value) { submit(id, value, false); });
    connect(number, &QDoubleSpinBox::editingFinished, this, [this] { finish(); });
    number->setEditingCanceledCallback([this] { gesture_.cancel(); });
    layout->addWidget(field);
  };
  const auto add_flag = [&](std::size_t i) {
    const auto& spec = core::kVideoRetimeBools[i]; const std::string id(spec.id);
    auto* box = flags_[i] = new MixedStateCheckBox(text(spec.label), this, defaults.*spec.member);
    box->setObjectName(QString::fromStdString(id)); box->setAccessibleName(box->text());
    (void)bindings_.leading(editor_, box, {.animatable=true, .property=id}, changed_, error_, this);
    connect(box, &QCheckBox::checkStateChanged, this, [this, id](Qt::CheckState state) {
      if (state != Qt::PartiallyChecked) submit(id, state == Qt::Checked, true);
    });
    layout->addWidget(box);
  };
  // Mapping first, then interpolation and its flow, cut and blur settings.
  add_choice(0); add_number(0); add_number(1); add_flag(1);
  add_choice(1); add_choice(2); add_choice(3); add_number(2);
  add_flag(0); add_number(3); add_number(4); add_number(5);
}

void VideoRetimeControls::refresh() {
  refreshing_ = true;
  constexpr std::array<std::string_view, 1> prefixes{"retime."};
  const auto properties = editor_.properties.common_properties({}, prefixes);
  const auto value = [&](std::string_view id) -> const core::PropertyDescriptor* {
    const auto it = std::ranges::find(properties, id, &core::PropertyDescriptor::id);
    return it == properties.end() ? nullptr : &*it;
  };
  const auto* speed = value("retime.speed");
  setVisible(speed != nullptr);
  if (!speed) { refreshing_ = false; return; }
  for (std::size_t i = 0; i < numbers_.size(); ++i)
    if (const auto* p = value(core::kVideoRetimeNumbers[i].id); p && !InspectorRefresh::preserve_pending_input(numbers_[i], editor_)) {
      const QSignalBlocker blocker(numbers_[i]);
      set_numeric_mixed(*numbers_[i], p->mixed, p->common_value ? std::optional{std::get<double>(*p->common_value)} : std::nullopt);
    }
  std::array<int, core::kVideoRetimeChoices.size()> selected{};
  for (std::size_t i = 0; i < choices_.size(); ++i) {
    const QSignalBlocker blocker(choices_[i]);
    const auto& spec = core::kVideoRetimeChoices[i];
    int index = -1;
    if (const auto* p = value(spec.id); p && !p->mixed && p->common_value)
      if (const auto parsed = core::parse_video_retime_choice(spec.id, std::get<std::string>(*p->common_value))) index = *parsed;
    choices_[i]->setCurrentIndex(index); selected[i] = index;
  }
  for (std::size_t i = 0; i < flags_.size(); ++i)
    if (const auto* p = value(core::kVideoRetimeBools[i].id)) {
      const QSignalBlocker blocker(flags_[i]);
      flags_[i]->setCheckState(p->mixed || !p->common_value ? Qt::PartiallyChecked : std::get<bool>(*p->common_value) ? Qt::Checked : Qt::Unchecked);
    }
  // Show the mapping control for the mode (both when mixed); flow settings only
  // when some selected clip can use optical flow.
  const int mode = selected[0], interpolation = selected[1];
  numbers_[0]->parentWidget()->setVisible(mode != int(core::VideoRetimeMode::remap));
  numbers_[1]->parentWidget()->setVisible(mode != int(core::VideoRetimeMode::speed));
  const bool video = value("retime.interpolation") != nullptr;
  choices_[1]->parentWidget()->setVisible(video);
  flags_[1]->setVisible(video);
  const bool flow = video && interpolation != int(core::VideoInterpolation::nearest) && interpolation != int(core::VideoInterpolation::blend);
  for (auto* widget : {choices_[2]->parentWidget(), choices_[3]->parentWidget(), numbers_[2]->parentWidget(),
                       static_cast<QWidget*>(flags_[0]), numbers_[3]->parentWidget(), numbers_[4]->parentWidget(), numbers_[5]->parentWidget()})
    widget->setVisible(flow);
  bindings_.refresh(); refreshing_ = false;
}

bool VideoRetimeControls::keyed_mode() const {
  if (editor_.timeline.auto_key()) return true;
  for (const auto& id : editor_.session.inspected_selection().ordered)
    if (const auto* track = editor_.session.document().find_base_animation_track(id, "retime.mode"); track && track->enabled) return true;
  return false;
}

void VideoRetimeControls::submit(std::string property, core::PropertyValue value, bool commit) {
  if (refreshing_ || (!gesture_ && editor_.session.transaction_active()) || !gesture_.begin("Edit Clip Retime") ||
      !gesture_.check(editor_.properties.stream_properties({{std::move(property), std::move(value)}}))) return;
  if (commit) finish(); else { refresh(); preview_(); }
}

void VideoRetimeControls::finish() { if (gesture_) gesture_.commit(); else refresh(); }

}  // namespace vecto::ui::windows
