#include "animation_clip_controls.hpp"

#include "animation_clip_events_controls.hpp"
#include "attribute_help.hpp"
#include "component_animation_controls.hpp"
#include "mixed_value_widgets.hpp"
#include "vecto/core/animation_clip_binding.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QStringList>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <string>

namespace vecto::ui::windows {
namespace {

QString name_text(const core::Document& document, const core::Uuid& id) {
  const auto name = document.name_of(id);
  return name.empty() ? QStringLiteral("an object") : QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

// What the clip is bound to, and the bound objects that no longer exist: their channels play nothing.
QString binding_summary(const core::Document& document, const core::AnimationClip& clip) {
  const auto targets = core::animation_clip_targets(clip);
  QStringList gone;
  for (const auto& binding : clip.bindings)
    if (!document.contains_node(binding.target)) gone << name_text(document, binding.slot);
  const auto bound = static_cast<qsizetype>(targets.size()) - gone.size();
  auto text = QStringLiteral("%1 objects of %2").arg(bound).arg(name_text(document, clip.root));
  if (core::animation_clip_maps_ids(clip)) text += QStringLiteral(", each bound once to the part it plays");
  if (clip.retarget_map) {
    const auto* map = core::find_retarget_map(document, *clip.retarget_map);
    text = map ? QStringLiteral("%1's motion on %2 through a Retarget Map")
                     .arg(name_text(document, map->source), name_text(document, clip.root))
               : QStringLiteral("%1, through a Retarget Map").arg(name_text(document, clip.root));
    std::string refusal;
    if (!core::animation_clip_played_source(document, clip, &refusal))
      text += QStringLiteral("\n⚠ %1 It plays nothing.").arg(QString::fromStdString(refusal));
  }
  if (clip.root_motion || clip.retarget_map) {
    const auto motion = core::animation_clip_root_motion(document, clip);
    text += motion == core::RootMotion::in_place   ? QStringLiteral("; Root Motion In Place")
            : motion == core::RootMotion::relative ? QStringLiteral("; Root Motion Relative")
                                                   : QStringLiteral("; Root Motion Absolute");
  }
  if (gone.size() == 1)
    text += QStringLiteral("\n⚠ A bound object no longer exists, so its channels play nothing: %1").arg(gone.front());
  else if (!gone.isEmpty())
    text += QStringLiteral("\n⚠ %1 bound objects no longer exist, so their channels play nothing: %2")
                .arg(gone.size())
                .arg(gone.join(QStringLiteral(", ")));
  return text;
}

QString root_motion_label(core::RootMotion motion) {
  switch (motion) {
    case core::RootMotion::in_place: return QStringLiteral("In Place");
    case core::RootMotion::relative: return QStringLiteral("Relative");
    case core::RootMotion::absolute: return QStringLiteral("Absolute");
  }
  return {};
}

}  // namespace

AnimationClipControls::AnimationClipControls(core::EditorServices& editor, std::function<void()> changed,
                                             std::function<void(QString)> failed, QWidget* parent)
    : QScrollArea(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName("animationClipAttributes");
  setFrameShape(QFrame::NoFrame);
  setWidgetResizable(true);
  auto* content = new QWidget(this);
  auto* layout = new QVBoxLayout(content);
  layout->setContentsMargins(8, 8, 8, 8);
  layout->setSpacing(6);

  auto* form = new QFormLayout;
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  name_ = new QLineEdit(content);
  name_->setObjectName("animation.clip.name");
  name_->setAccessibleName("Clip name");
  bind_attribute_help(name_, QStringLiteral("animation.clip.name"));
  form->addRow("Name", name_);
  connect(name_, &QLineEdit::editingFinished, this, [this] {
    if (refreshing_ || !target_) return;
    const auto& document = editor_.session.document();
    const auto* clip = document.find_animation_clip(*target_);
    const auto* source = clip ? document.find_animation_source(clip->source) : nullptr;
    const auto text = name_->text().trimmed().toStdString();
    if (!source || source->name == text) return;
    after(editor_.timeline.rename_animation_source(source->id, text));
  });
  const auto label = [&](QString title, QString name) {
    auto* created = new QLabel(content);
    created->setObjectName(name);
    created->setWordWrap(true);
    bind_attribute_help(created, name);
    form->addRow(title, created);
    return created;
  };
  plays_on_ = label("Plays on", QStringLiteral("animation.clip.plays_on"));
  lane_ = label("Lane", QStringLiteral("animation.clip.lane"));
  source_ = label("Source", QStringLiteral("animation.clip.source"));
  // Action of and Loop (GAME-003): metadata of the clips' sources, never animated. The items
  // depend on the selected clips (refresh_action).
  action_of_ = new QComboBox(content);
  action_of_->setObjectName(QStringLiteral("animation.clip.action_of"));
  action_of_->setAccessibleName(QStringLiteral("Action of"));
  bind_attribute_help(action_of_, QStringLiteral("animation.clip.action_of"));
  form->addRow(QStringLiteral("Action of"), action_of_);
  connect(action_of_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    if (refreshing_ || targets_.empty() || index < 0) return;
    const auto data = action_of_->itemData(index).toString().toStdString();
    after(editor_.timeline.assign_animation_sources(
        selected_sources(), data.empty() ? std::nullopt : std::optional{core::Uuid{data}}));
  });
  action_loop_ = new MixedStateCheckBox(QStringLiteral("Loop"), content, false);
  action_loop_->setObjectName(QStringLiteral("animation.clip.loop"));
  bind_attribute_help(action_loop_, QStringLiteral("animation.clip.loop"));
  form->addRow(QString(), action_loop_);
  connect(action_loop_, &QCheckBox::clicked, this, [this] {
    if (refreshing_ || targets_.empty()) return;
    after(editor_.timeline.set_animation_sources_loop(selected_sources(), action_loop_->checkState() == Qt::Checked));
  });
  bindings_ = label("Binds", QStringLiteral("animation.clip.bindings"));
  layout->addLayout(form);

  const auto button = [&](QString text, QString name) {
    auto* created = new QPushButton(text, content);
    created->setObjectName(name);
    bind_attribute_help(created, name);
    return created;
  };
  // Timing in scene frames, like keys.
  const auto frames = [&](QString title, QString name, double minimum) {
    auto* row = ui::make_numeric_field(title, 0, {
        .object_name = name, .minimum = minimum, .maximum = 1000000, .decimals = 2, .step = 1, .fine = 0.1,
        .keyboard_tracking = false}, content);
    auto* field = row->editor();
    bind_attribute_help(field, name);
    field->setEditingCanceledCallback([this] { finish(true); });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { finish(false); });
    layout->addWidget(row);
    return field;
  };
  start_ = frames("Start", QStringLiteral("animation.clip.start"), -1000000);
  end_ = frames("End", QStringLiteral("animation.clip.end"), -1000000);
  cycle_length_ = frames("Cycle Length", QStringLiteral("animation.clip.cycle_length"), 0.01);
  connect(start_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    edit_timing([value](core::AnimationClipTiming& timing) { timing.start = value; }, "Clip Start");
  });
  connect(end_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    edit_timing([value](core::AnimationClipTiming& timing) { timing.end = value; }, "Clip End");
  });
  connect(cycle_length_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    edit_timing([value](core::AnimationClipTiming& timing) {
      if (timing.cycle_length > 0.0) timing = core::animation_clip_stretched(timing, value / timing.cycle_length);
    }, "Clip Cycle Length");
  });
  auto* repeat = new MixedStateCheckBox("Repeat", content, true);
  repeat_ = repeat;
  repeat_->setObjectName("animation.clip.repeat");
  bind_attribute_help(repeat_, QStringLiteral("animation.clip.repeat"));
  layout->addWidget(repeat_);
  connect(repeat_, &QCheckBox::clicked, this, [this] {
    if (refreshing_ || targets_.empty()) return;
    const bool on = repeat_->checkState() == Qt::Checked;
    edit_timing([on](core::AnimationClipTiming& timing) { timing = core::animation_clip_repeated(timing, on); }, "Clip Repeat");
    finish(false);
  });
  auto* policies = new QFormLayout;
  const auto policy = [&](QString title, QString name) {
    auto* combo = new QComboBox(content);
    combo->setObjectName(name);
    combo->setAccessibleName(title);
    combo->addItem("Inherit", QStringLiteral("inherit"));
    combo->addItem("None", QStringLiteral("none"));
    bind_attribute_help(combo, name);
    policies->addRow(title, combo);
    return combo;
  };
  before_ = policy("Before", QStringLiteral("animation.clip.before"));
  after_ = policy("After", QStringLiteral("animation.clip.after"));
  // Root Motion is a clip setting like its timing, never animated. Its items depend on the
  // selected clips (refresh): Map Default only when every one plays through a Retarget Map.
  root_motion_ = new QComboBox(content);
  root_motion_->setObjectName(QStringLiteral("animation.clip.root_motion"));
  root_motion_->setAccessibleName(QStringLiteral("Root Motion"));
  bind_attribute_help(root_motion_, QStringLiteral("animation.clip.root_motion"));
  policies->addRow(QStringLiteral("Root Motion"), root_motion_);
  layout->addLayout(policies);
  connect(root_motion_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    if (refreshing_ || targets_.empty() || index < 0) return;
    const auto data = root_motion_->itemData(index).toString().toStdString();
    const auto motion = core::parse_root_motion(data);
    if (!motion && data != "map") return;
    after(editor_.timeline.set_animation_clip_root_motion(targets_, motion));
  });
  const auto policy_changed = [this](QComboBox* combo, bool before) {
    connect(combo, qOverload<int>(&QComboBox::activated), this, [this, combo, before](int index) {
      if (refreshing_ || targets_.empty() || index < 0) return;
      const auto value = core::parse_animation_clip_policy(combo->itemData(index).toString().toStdString());
      if (!value) return;
      edit_timing([value, before](core::AnimationClipTiming& timing) {
        (before ? timing.before : timing.after) = *value;
        if (*value == core::AnimationClipPolicy::inherit) timing.repeat = false;
      }, before ? "Clip Before" : "Clip After");
      finish(false);
    });
  };
  policy_changed(before_, true);
  policy_changed(after_, false);

  // Blend In and Blend Out are keyable, like a layer's Weight.
  const auto blend = [&](QString title, QString name, std::string_view property) {
    auto* row = ui::make_numeric_field(title, 0, {
        .object_name = name, .minimum = 0, .maximum = 1000000, .decimals = 2, .step = 1, .fine = 0.1,
        .keyboard_tracking = false}, content);
    auto* field = row->editor();
    bind_attribute_help(field, name);
    auto* host = new QWidget(content);
    auto* host_layout = new QHBoxLayout(host);
    host_layout->setContentsMargins(0, 0, 0, 0);
    host_layout->setSpacing(3);
    host_layout->addWidget(component_key(editor_, title, [this, property] {
      std::vector<core::AnimationPropertyAddress> addresses;
      for (const auto& clip : targets_) addresses.push_back({clip, std::string(property)});
      return addresses;
    }, changed_, failed_, host, field));
    host_layout->addWidget(row, 1);
    layout->addWidget(host);
    field->setEditingCanceledCallback([this] { finish(true); });
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { finish(false); });
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, property](double value) {
      if (refreshing_ || targets_.empty()) return;
      gesture_.set_artboard_scope(true);
      if (!gesture_ && !gesture_.begin("Clip Blend")) return;
      const bool in = property == core::kAnimationClipBlendIn;
      (void)gesture_.check(editor_.timeline.set_animation_clip_blend(
          targets_, in ? std::optional{value} : std::nullopt, in ? std::nullopt : std::optional{value}));
      changed_();
    });
    return field;
  };
  blend_in_ = blend("Blend In", QStringLiteral("animation.clip.blend_in"), core::kAnimationClipBlendIn);
  blend_out_ = blend("Blend Out", QStringLiteral("animation.clip.blend_out"), core::kAnimationClipBlendOut);

  auto* edits = new QWidget(content);
  auto* edits_layout = new QHBoxLayout(edits);
  edits_layout->setContentsMargins(0, 0, 0, 0);
  edits_layout->setSpacing(6);
  split_ = button("Split", QStringLiteral("animation.clip.split"));
  duplicate_ = button("Duplicate", QStringLiteral("animation.clip.duplicate"));
  make_unique_ = button("Make Unique", QStringLiteral("animation.clip.make_unique"));
  for (auto* entry : {split_, duplicate_, make_unique_}) edits_layout->addWidget(entry, 1);
  layout->addWidget(edits);
  connect(split_, &QPushButton::clicked, this, [this] {
    if (!targets_.empty()) after(editor_.timeline.split_animation_clips(targets_, editor_.timeline.current_frame()));
  });
  connect(duplicate_, &QPushButton::clicked, this, [this] {
    if (!targets_.empty()) after(editor_.timeline.duplicate_animation_clips(targets_, std::nullopt));
  });
  connect(make_unique_, &QPushButton::clicked, this, [this] {
    if (!targets_.empty()) after(editor_.timeline.make_animation_clips_unique(targets_));
  });

  edit_source_ = button("Edit Source", QStringLiteral("animation.clip.edit_source"));
  layout->addWidget(edit_source_);
  connect(edit_source_, &QPushButton::clicked, this, [this] {
    if (!target_) return;
    const bool editing = editor_.timeline.source_edit_clip() == target_;
    after(editor_.timeline.edit_animation_source(editing ? std::nullopt : target_));
  });
  auto* row = new QWidget(content);
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(6);
  flatten_ = button("Flatten to Keys", QStringLiteral("animation.clip.flatten"));
  delete_ = button("Delete Clip", QStringLiteral("animation.clip.delete"));
  row_layout->addWidget(flatten_, 1);
  row_layout->addWidget(delete_, 1);
  layout->addWidget(row);
  connect(flatten_, &QPushButton::clicked, this, [this] {
    if (!targets_.empty()) after(editor_.timeline.flatten_animation_clips(targets_));
  });
  connect(delete_, &QPushButton::clicked, this, [this] {
    if (!targets_.empty()) after(editor_.timeline.delete_animation_clips(targets_));
  });

  // GAME-031: the Events section, last.
  events_ = new AnimationClipEventsControls(editor_, changed_, failed_, content);
  layout->addWidget(events_);

  layout->addStretch();
  setWidget(content);
  refresh();
}

void AnimationClipControls::refresh() {
  if (gesture_) return;
  refreshing_ = true;
  targets_ = editor_.timeline.selected_animation_clips();
  target_ = targets_.empty() ? std::nullopt : std::optional{targets_.back()};
  const auto& document = editor_.session.document();
  const auto* clip = target_ ? document.find_animation_clip(*target_) : nullptr;
  widget()->setEnabled(clip != nullptr);
  const bool single = targets_.size() == 1;
  name_->setEnabled(single);
  edit_source_->setEnabled(single);
  if (clip) {
    const auto* source = document.find_animation_source(clip->source);
    if (!name_->hasFocus())
      name_->setText(single && source ? QString::fromStdString(source->name) : QString{});
    name_->setPlaceholderText(single ? QString{} : QStringLiteral("%1 clips").arg(targets_.size()));
    const auto* layer = clip->layer ? document.find_animation_layer(*clip->layer) : nullptr;
    plays_on_->setText(layer ? QStringLiteral("Layer ") + QString::fromStdString(layer->name) : QStringLiteral("Base"));
    const auto root = document.name_of(clip->root);
    lane_->setText(QString::fromUtf8(root.data(), static_cast<qsizetype>(root.size())));
    if (source) {
      // A shared source changes every clip placing it, so say how many.
      const auto uses = std::ranges::count(document.animation_clips(), source->id, &core::AnimationClip::source);
      const auto objects = core::animation_clip_targets(*clip).size();
      auto text = QStringLiteral("%1 channels on %2 objects, keys %3 to %4")
                      .arg(source->tracks.size())
                      .arg(objects)
                      .arg(source->range_start)
                      .arg(source->range_end);
      if (const auto sheets = source->sheets.size(); sheets > 0)
        text += sheets == 1 ? QStringLiteral(", drawing exposures of 1 Drawing Layer")
                            : QStringLiteral(", drawing exposures of %1 Drawing Layers").arg(sheets);
      if (uses > 1) text += QStringLiteral("; shared by %1 clips").arg(uses);
      source_->setText(text);
    }
    bindings_->setText(binding_summary(document, *clip));
    std::vector<const core::AnimationClip*> clips;
    for (const auto& id : targets_)
      if (const auto* entry = document.find_animation_clip(id)) clips.push_back(entry);
    const auto all = [&](const auto& read) {
      return std::ranges::all_of(clips, [&](const auto* entry) { return read(*entry) == read(*clip); });
    };
    set_numeric_mixed(*start_, !all([](const auto& c) { return c.start; }), clip->start);
    set_numeric_mixed(*end_, !all([](const auto& c) { return c.end; }), clip->end);
    set_numeric_mixed(*cycle_length_, !all([](const auto& c) { return c.cycle_length; }), clip->cycle_length);
    const auto frame = editor_.timeline.current_frame();
    const auto blend_in = [&](const core::AnimationClip& c) { return core::animation_clip_blend_in_at(document, c, frame); };
    const auto blend_out = [&](const core::AnimationClip& c) { return core::animation_clip_blend_out_at(document, c, frame); };
    set_numeric_mixed(*blend_in_, !all(blend_in), blend_in(*clip));
    set_numeric_mixed(*blend_out_, !all(blend_out), blend_out(*clip));
    // A single-key clip has no cycle to stretch or repeat.
    const bool cycles = std::ranges::all_of(clips, [](const auto* entry) { return entry->cycle_length > 0.0; });
    cycle_length_->setEnabled(cycles);
    repeat_->setEnabled(cycles);
    repeat_->setCheckState(!all([](const auto& c) { return c.repeat; }) ? Qt::PartiallyChecked
                           : clip->repeat ? Qt::Checked : Qt::Unchecked);
    set_combo_mixed(*before_, !all([](const auto& c) { return c.before; }),
                    clip->before == core::AnimationClipPolicy::inherit ? 0 : 1);
    set_combo_mixed(*after_, !all([](const auto& c) { return c.after; }),
                    clip->after == core::AnimationClipPolicy::inherit ? 0 : 1);
    refresh_root_motion(clips);
    refresh_action(clips);
    make_unique_->setEnabled(std::ranges::any_of(clips, [&](const auto* entry) {
      return std::ranges::count(document.animation_clips(), entry->source, &core::AnimationClip::source) > 1;
    }));
    const bool editing = editor_.timeline.source_edit_clip() == clip->id;
    edit_source_->setText(editing ? QStringLiteral("Back from Source") : QStringLiteral("Edit Source"));
  }
  events_->refresh(targets_);  // GAME-031
  refreshing_ = false;
}

void AnimationClipControls::refresh_root_motion(const std::vector<const core::AnimationClip*>& clips) {
  const auto& document = editor_.session.document();
  const bool retargeted = !clips.empty() && std::ranges::all_of(clips, [](const auto* clip) {
    return clip->retarget_map.has_value();
  });
  // A retargeted clip without its own setting follows its map; any other clip plays Absolute.
  const auto choice = [&](const core::AnimationClip& clip) -> std::string {
    if (retargeted && !clip.root_motion) return "map";
    return std::string(core::root_motion_name(clip.root_motion.value_or(core::RootMotion::absolute)));
  };
  root_motion_->clear();
  if (retargeted) {
    const auto* map = core::find_retarget_map(document, *clips.front()->retarget_map);
    const auto shared = map && std::ranges::all_of(clips, [&](const auto* clip) {
      return clip->retarget_map == clips.front()->retarget_map;
    });
    auto label = QStringLiteral("Map Default");
    if (shared) label += QStringLiteral(" (%1)").arg(root_motion_label(map->root_motion));
    root_motion_->addItem(label, QStringLiteral("map"));
  }
  for (const auto motion : {core::RootMotion::in_place, core::RootMotion::relative, core::RootMotion::absolute})
    root_motion_->addItem(root_motion_label(motion), QString::fromStdString(std::string(core::root_motion_name(motion))));
  if (clips.empty()) return;
  const auto first = choice(*clips.front());
  const bool mixed = std::ranges::any_of(clips, [&](const auto* clip) { return choice(*clip) != first; });
  set_combo_mixed(*root_motion_, mixed, root_motion_->findData(QString::fromStdString(first)));
}

void AnimationClipControls::edit_timing(const std::function<void(core::AnimationClipTiming&)>& change,
                                        const char* label) {
  if (refreshing_ || targets_.empty()) return;
  gesture_.set_artboard_scope(true);
  if (!gesture_) {
    if (!gesture_.begin(label)) return;
    gesture_original_.clear();
    const auto& document = editor_.session.document();
    for (const auto& id : targets_)
      if (const auto* clip = document.find_animation_clip(id))
        gesture_original_.emplace_back(id, core::animation_clip_timing(*clip));
  }
  auto edits = gesture_original_;
  for (auto& [id, timing] : edits) change(timing);
  (void)gesture_.check(editor_.timeline.stream_animation_clip_timings(edits));
  changed_();
}

void AnimationClipControls::finish(bool cancel) {
  if (!gesture_) return;
  if (cancel) gesture_.cancel();
  else gesture_.commit();
}

std::vector<core::Uuid> AnimationClipControls::selected_sources() const {
  const auto& document = editor_.session.document();
  std::vector<core::Uuid> sources;
  for (const auto& id : targets_)
    if (const auto* clip = document.find_animation_clip(id);
        clip && std::ranges::find(sources, clip->source) == sources.end())
      sources.push_back(clip->source);
  return sources;
}

void AnimationClipControls::refresh_action(const std::vector<const core::AnimationClip*>& clips) {
  const auto& document = editor_.session.document();
  std::vector<const core::AnimationSource*> sources;
  for (const auto& id : selected_sources())
    if (const auto* source = document.find_animation_source(id)) sources.push_back(source);
  action_of_->setEnabled(!sources.empty());
  action_loop_->setEnabled(!sources.empty());
  if (sources.empty()) return;
  // None, then the clip's root and the Groups and Bones above it, then a character elsewhere.
  action_of_->clear();
  action_of_->addItem(QStringLiteral("None"), QString());
  const auto add = [&](const core::Uuid& id) {
    const auto text = QString::fromStdString(id.text());
    if (action_of_->findData(text) >= 0) return;
    const auto name = document.name_of(id);
    action_of_->addItem(name.empty() ? QStringLiteral("Unnamed")
                                     : QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size())), text);
  };
  for (std::optional<core::Uuid> cursor = clips.back()->root; cursor; cursor = document.parent_of(*cursor))
    if (document.find_group(*cursor) || core::bone_of(document, *cursor)) add(*cursor);
  for (const auto* source : sources)
    if (source->character && document.contains_node(*source->character)) add(*source->character);
  const auto character = sources.front()->character;
  const bool same = std::ranges::all_of(sources, [&](const auto* source) { return source->character == character; });
  set_combo_mixed(*action_of_, !same,
                  action_of_->findData(character ? QString::fromStdString(character->text()) : QString()));
  const bool loop = sources.front()->loop;
  const bool same_loop = std::ranges::all_of(sources, [&](const auto* source) { return source->loop == loop; });
  action_loop_->setCheckState(!same_loop ? Qt::PartiallyChecked : loop ? Qt::Checked : Qt::Unchecked);
}

void AnimationClipControls::after(const core::ActionResult& result) {
  if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
  changed_();
  refresh();
}

}  // namespace vecto::ui::windows
