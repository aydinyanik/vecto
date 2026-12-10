#include "character_actions_controls.hpp"

#include "../numeric_field.hpp"
#include "../numeric_field_factory.hpp"
#include "attribute_help.hpp"
#include "attribute_list_row.hpp"
#include "collapsible_attribute_section.hpp"
#include "mixed_value_widgets.hpp"
#include "product_dialog.hpp"
#include "ui_icons.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace vecto::ui::windows {
namespace {

QString text_of(const std::string& text) { return QString::fromStdString(text); }

// A frame as typed: whole frames without decimals.
QString frame_text(double frame) {
  return std::abs(frame - std::round(frame)) < 1e-6 ? QString::number(static_cast<long long>(std::llround(frame)))
                                                    : QString::number(frame, 'f', 1);
}

// "0–30 · 1.00 s": the Action's frames and its length at its own frame rate.
QString range_text(const core::AnimationSource& source) {
  const double seconds = source.capture_fps > 0.0 ? (source.range_end - source.range_start) / source.capture_fps : 0.0;
  return QStringLiteral("%1–%2 · %3 s")
      .arg(frame_text(source.range_start), frame_text(source.range_end), QString::number(seconds, 'f', 2));
}

// What a row shows; a change rebuilds the rows.
QString row_signature(const core::AnimationSource& source, bool playing) {
  return QStringLiteral("%1|%2|%3|%4|%5")
      .arg(text_of(source.id.text()), text_of(source.name), source.loop ? QStringLiteral("1") : QStringLiteral("0"),
           range_text(source), playing ? QStringLiteral("1") : QStringLiteral("0"));
}

bool inside(const core::Document& document, const core::Uuid& object, const core::Uuid& root) {
  for (std::optional<core::Uuid> cursor = object; cursor; cursor = document.parent_of(*cursor))
    if (*cursor == root) return true;
  return false;
}

// A clip of the Action on this character, otherwise any clip of it; empty when none places it.
std::optional<core::Uuid> action_clip(const core::Document& document, const core::Uuid& source,
                                      const core::Uuid& character) {
  std::optional<core::Uuid> found;
  for (const auto& clip : document.animation_clips()) {
    if (clip.source != source) continue;
    if (inside(document, clip.root, character)) return clip.id;
    if (!found) found = clip.id;
  }
  return found;
}

QToolButton* row_button(QWidget* row, QStringView icon, const QString& name) {
  auto* button = new QToolButton(row);
  button->setObjectName(name);
  set_icon_button(button, icon, QString(), {16, 16});
  button->setFixedSize(24, 24);
  button->setAutoRaise(true);
  bind_attribute_help(button, name);
  return button;
}

}  // namespace

CharacterActionsControls::CharacterActionsControls(core::EditorServices& editor, std::function<void()> changed,
                                                   std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("animation.actions"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 0, 0, 0);
  // GAME-046: the shared folding header, open by default; the Attributes panel remembers the fold.
  auto* body = new QWidget(this);
  auto* layout = new QVBoxLayout(body);
  layout->setContentsMargins(4, 0, 4, 4);
  layout->setSpacing(6);
  auto* section = new CollapsibleAttributeSection(QStringLiteral("Actions"), body, this);
  bind_attribute_help(section->findChild<QToolButton*>(QStringLiteral("attributeSectionHeader")),
                      QStringLiteral("animation.action.list"));
  outer->addWidget(section);

  auto* rows = new QWidget(this);
  rows_layout_ = new QVBoxLayout(rows);
  rows_layout_->setContentsMargins(0, 0, 0, 0);
  rows_layout_->setSpacing(2);
  layout->addWidget(rows);

  empty_ = new QLabel(QStringLiteral("No Actions yet. Key one motion, such as a walk cycle, then New Action."), this);
  empty_->setObjectName(QStringLiteral("animation.action.empty"));
  empty_->setWordWrap(true);
  empty_->setForegroundRole(QPalette::PlaceholderText);
  layout->addWidget(empty_);

  // New Action, where its frames come from, and Loop on one line; the frames it will use below.
  auto* create = new QWidget(this);
  auto* create_layout = new QHBoxLayout(create);
  create_layout->setContentsMargins(0, 0, 0, 0);
  create_layout->setSpacing(6);
  new_action_ = new QPushButton(QStringLiteral("New Action"), create);
  new_action_->setObjectName(QStringLiteral("animation.action.new"));
  bind_attribute_help(new_action_, QStringLiteral("animation.action.new"));
  create_layout->addWidget(new_action_);
  from_ = new QComboBox(create);
  from_->setObjectName(QStringLiteral("animation.action.from"));
  from_->setAccessibleName(QStringLiteral("New Action frames"));
  from_->addItems({QStringLiteral("From Keys"), QStringLiteral("From Preview Range"), QStringLiteral("From Custom Range")});
  bind_attribute_help(from_, QStringLiteral("animation.action.from"));
  create_layout->addWidget(from_, 1);
  new_loop_ = new QCheckBox(QStringLiteral("Loop"), create);
  new_loop_->setObjectName(QStringLiteral("animation.action.new_loop"));
  bind_attribute_help(new_loop_, QStringLiteral("animation.action.new_loop"));
  create_layout->addWidget(new_loop_);
  layout->addWidget(create);

  // Custom Range: the first and last frame, in whole scene frames.
  range_ = new QWidget(this);
  auto* range_layout = new QHBoxLayout(range_);
  range_layout->setContentsMargins(0, 0, 0, 0);
  range_layout->setSpacing(6);
  const auto frame_field = [&](const QString& title, const QString& name) {
    auto* row = ui::make_numeric_field(title, 0, {
        .object_name = name, .minimum = -1000000, .maximum = 1000000, .decimals = 0, .step = 1,
        .keyboard_tracking = false}, range_);
    auto* field = row->editor();
    bind_attribute_help(field, name);
    connect(field, &QDoubleSpinBox::editingFinished, this, [this] { range_typed_ = true; });
    connect(field, &QDoubleSpinBox::valueChanged, this, [this] { update_new_action(); });
    range_layout->addWidget(row, 1);
    return field;
  };
  start_ = frame_field(QStringLiteral("Start"), QStringLiteral("animation.action.start"));
  end_ = frame_field(QStringLiteral("End"), QStringLiteral("animation.action.end"));
  layout->addWidget(range_);

  new_hint_ = new QLabel(this);
  new_hint_->setObjectName(QStringLiteral("animation.action.frames"));
  new_hint_->setWordWrap(true);
  new_hint_->setForegroundRole(QPalette::PlaceholderText);
  layout->addWidget(new_hint_);

  connect(from_, &QComboBox::currentIndexChanged, this, [this] { update_new_action(); });
  connect(new_loop_, &QCheckBox::toggled, this, [this] {
    loop_chosen_ = true;
    update_new_action();
  });
  connect(new_action_, &QPushButton::clicked, this, [this] {
    stop_playing();
    const auto frames = new_action_frames();
    if (!frames) return;
    const bool loop = new_loop_->isChecked();
    core::Uuid created;
    // A loop's last frame repeats its first, so the cycle stops just before it.
    const auto result = from_->currentIndex() == 0
        ? editor_.timeline.create_action_from_keys(character_, loop, {}, &created)
        : editor_.timeline.create_action_from_range(character_, frames->first, loop ? frames->second
                                                                                     : frames->second + 1.0,
                                                    {}, &created, nullptr, loop);
    if (result.ok) {
      selected_ = {created};
      active_ = created;
    }
    after(result);
  });
  // While Play runs, a playback that ends by itself (Loop off) puts the transport back.
  playback_watch_ = new QTimer(this);
  playback_watch_->setInterval(250);
  connect(playback_watch_, &QTimer::timeout, this, [this] {
    if (!playing_ || editor_.timeline.playing()) return;
    stop_playing();
    rebuild_rows();
    if (changed_) changed_();
  });
  hide();
}

CharacterActionsControls::~CharacterActionsControls() { stop_playing(); }

int CharacterActionsControls::refresh() {
  const auto& document = editor_.session.document();
  const auto& selection = editor_.session.inspected_selection();
  // One Group or Bone that is a defined character's root (GAME-046, approved answer A2). Actions
  // of an undefined object stay in the document and show again once it is defined.
  const bool root = selection.ordered.size() == 1 && selection.primary &&
      (document.find_group(*selection.primary) || core::bone_of(document, *selection.primary)) &&
      document.characters.find(*selection.primary);
  if (!root) {
    stop_playing();
    hide();
    return 0;
  }
  if (character_ != *selection.primary) {
    stop_playing();
    character_ = *selection.primary;
    selected_.clear();
    active_.reset();
    range_typed_ = false;
    loop_chosen_ = false;
    // Another character's rows always go, even when both have none to show.
    shown_ = QStringList{QStringLiteral("rebuild")};
  }
  // Play ends with the playback.
  if (playing_ && !editor_.timeline.playing()) stop_playing();
  if (!range_typed_ && !start_->hasFocus() && !end_->hasFocus()) {
    const auto range = editor_.timeline.preview_timeline();
    const QSignalBlocker block_start(start_);
    const QSignalBlocker block_end(end_);
    start_->setValue(range.playback_start);
    end_->setValue(range.playback_end);
  }
  rebuild_rows();
  update_new_action();
  show();
  return 1;
}

std::optional<std::pair<double, double>> CharacterActionsControls::new_action_frames() const {
  std::pair<double, double> frames;
  switch (from_->currentIndex()) {
    case 0: {
      const auto span = core::animation_character_key_span(editor_.session.document(), character_);
      if (!span) return std::nullopt;
      frames = {span->first, span->last};
      break;
    }
    case 1: {
      const auto range = editor_.timeline.preview_timeline();
      frames = {double(range.playback_start), double(range.playback_end)};
      break;
    }
    default:
      frames = {start_->value(), end_->value()};
  }
  if (frames.second <= frames.first) return std::nullopt;
  return frames;
}

void CharacterActionsControls::update_new_action() {
  const int from = from_->currentIndex();
  range_->setVisible(from == 2);
  // Loop follows the keys (on when the last key frame repeats the first) until it is clicked.
  if (!loop_chosen_) {
    const auto span = from == 0 ? core::animation_character_key_span(editor_.session.document(), character_)
                                : std::nullopt;
    const QSignalBlocker block(new_loop_);
    new_loop_->setChecked(span && span->closes);
  }
  const auto frames = new_action_frames();
  new_action_->setEnabled(frames.has_value());
  if (!frames) {
    new_hint_->setText(from == 0 ? QStringLiteral("No motion keyed outside this character's Actions yet.")
                                 : QStringLiteral("The last frame must come after the first."));
    return;
  }
  const auto first = frame_text(frames->first);
  const auto last = frame_text(frames->second);
  const double length = frames->second - frames->first;
  new_hint_->setText(new_loop_->isChecked()
      ? QStringLiteral("Frames %1–%2: a %3-frame cycle; frame %2 repeats frame %1.").arg(first, last, frame_text(length))
      : QStringLiteral("Frames %1–%2: %3 frames, played once.").arg(first, last, frame_text(length + 1.0)));
}

void CharacterActionsControls::rebuild_rows() {
  const auto& document = editor_.session.document();
  const auto actions = core::animation_character_actions(document, character_);
  // Selections of Actions that are gone or no longer this character's are dropped.
  std::erase_if(selected_, [&](const core::Uuid& id) {
    return std::ranges::none_of(actions, [&](const core::AnimationSource* source) { return source->id == id; });
  });
  if (active_ && std::ranges::find(selected_, *active_) == selected_.end()) active_.reset();
  QStringList signature;
  for (const auto* source : actions) signature << row_signature(*source, playing_ == source->id);
  if (signature != shown_) {
    shown_ = signature;
    // Rows go later: a row's own button may be what changed the list.
    for (const auto& row : rows_) {
      rows_layout_->removeWidget(row.row);
      row.row->hide();
      row.row->deleteLater();
    }
    rows_.clear();
    for (const auto* source : actions) add_row(source->id);
  }
  for (const auto& row : rows_) {
    const bool selected = std::ranges::find(selected_, row.source) != selected_.end();
    row.row->set_selected(selected);
    row.row->set_active(active_ == row.source);
    if (auto* name = row.row->findChild<QLabel*>(QStringLiteral("animation.action.name")))
      name->setForegroundRole(selected ? QPalette::HighlightedText : QPalette::WindowText);
  }
  empty_->setVisible(actions.empty());
}

void CharacterActionsControls::add_row(const core::Uuid& id) {
  const auto* source = editor_.session.document().find_animation_source(id);
  if (!source) return;
  const auto name = text_of(source->name);
  auto* row = new AttributeListRow(QColor(), QColor(),
                                   [this, id](Qt::KeyboardModifiers modifiers) { press_row(id, modifiers); },
                                   rows_layout_->parentWidget());
  row->setObjectName(QStringLiteral("animation.action"));
  row->setAccessibleName(QStringLiteral("Action %1").arg(name));
  row->setMinimumHeight(32);
  // The row's Selection colour shows through its labels, and its buttons sit flat until hovered.
  row->setStyleSheet(QStringLiteral("QLabel, QCheckBox { background: transparent; }"
                                    "QToolButton:!hover:!pressed { background: transparent; border-color: transparent; }"));
  bind_attribute_help(row, QStringLiteral("animation.action"));
  row->set_double_clicked([this, id] { open_action(id); });
  auto* line = new QHBoxLayout(row);
  line->setContentsMargins(4, 4, 6, 4);
  line->setSpacing(4);

  auto* play = row_button(row, playing_ == id ? u"pause" : u"play", QStringLiteral("animation.action.play"));
  play->setAccessibleName((playing_ == id ? QStringLiteral("Pause %1") : QStringLiteral("Play %1")).arg(name));
  connect(play, &QToolButton::clicked, this, [this, id] { toggle_play(id); });
  line->addWidget(play);

  auto* label = new QLabel(name, row);
  label->setObjectName(QStringLiteral("animation.action.name"));
  auto font = label->font();
  font.setBold(true);
  label->setFont(font);
  line->addWidget(label);

  auto* detail = new QLabel(range_text(*source), row);
  detail->setObjectName(QStringLiteral("animation.action.range"));
  detail->setForegroundRole(QPalette::PlaceholderText);
  detail->setContentsMargins(6, 0, 0, 0);
  // A narrow panel clips the frames rather than widening the section.
  detail->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  line->addWidget(detail, 1);

  auto* loop = new MixedStateCheckBox(QStringLiteral("Loop"), row, false);
  loop->setObjectName(QStringLiteral("animation.action.loop"));
  loop->setAccessibleName(QStringLiteral("Loop %1").arg(name));
  loop->setChecked(source->loop);
  bind_attribute_help(loop, QStringLiteral("animation.action.loop"));
  connect(loop, &QCheckBox::clicked, this, [this, id, loop] {
    // On a selected row Loop sets every selected row; otherwise only this one.
    const bool on = loop->checkState() == Qt::Checked;
    const bool in_selection = std::ranges::find(selected_, id) != selected_.end();
    after(editor_.timeline.set_animation_sources_loop(in_selection ? selected_ : std::vector{id}, on));
  });
  line->addWidget(loop);

  auto* more = row_button(row, u"ellipsis", QStringLiteral("animation.action.menu"));
  more->setAccessibleName(QStringLiteral("%1 commands").arg(name));
  connect(more, &QToolButton::clicked, this, [this, id, more] { row_menu(id, more); });
  line->addWidget(more);

  rows_.push_back({id, row});
  rows_layout_->addWidget(row);
}

void CharacterActionsControls::press_row(const core::Uuid& id, Qt::KeyboardModifiers modifiers) {
  if (modifiers.testFlag(Qt::ControlModifier)) {
    if (!std::erase(selected_, id)) selected_.push_back(id);
  } else if (modifiers.testFlag(Qt::ShiftModifier) && active_) {
    // From the active row to this one, in list order.
    const auto at = [&](const core::Uuid& source) {
      return std::ranges::find(rows_, source, &Row::source) - rows_.begin();
    };
    const auto from = at(*active_);
    const auto to = at(id);
    const auto low = std::min(from, to);
    const auto high = std::max(from, to);
    selected_.clear();
    for (auto index = low; index <= high && index < static_cast<std::ptrdiff_t>(rows_.size()); ++index)
      selected_.push_back(rows_[static_cast<std::size_t>(index)].source);
  } else {
    selected_ = {id};
  }
  active_ = std::ranges::find(selected_, id) != selected_.end() ? std::optional{id} : std::nullopt;
  rebuild_rows();
}

void CharacterActionsControls::open_action(const core::Uuid& id) {
  stop_playing();
  const auto& document = editor_.session.document();
  const auto* source = document.find_animation_source(id);
  if (!source) return;
  auto& timeline = editor_.timeline;
  auto clip = action_clip(document, id, character_);
  if (!clip) {
    // Not on the Timeline yet: placed on the character at the playhead first.
    const bool own = std::ranges::all_of(source->tracks, [&](const core::AnimationTrack& track) {
      return inside(document, track.owner, character_);
    });
    core::Uuid created;
    const auto placed = own
        ? timeline.place_animation_source(id, std::nullopt, timeline.current_frame(), &created)
        : timeline.apply_animation_source(id, character_, std::nullopt, std::nullopt, {}, std::nullopt, std::nullopt,
                                          &created);
    if (!placed.ok) return after(placed);
    clip = created;
  }
  (void)timeline.select_animation_clips({*clip});
  after(timeline.edit_animation_source(*clip));
}

void CharacterActionsControls::toggle_play(const core::Uuid& id) {
  const bool same = playing_ == id;
  stop_playing();
  if (same) {
    rebuild_rows();
    // The Timeline restarts or stops its playback clock on the change notice.
    if (changed_) changed_();
    return;
  }
  const auto& document = editor_.session.document();
  const auto* source = document.find_animation_source(id);
  if (!source) return;
  const auto clip_id = action_clip(document, id, character_);
  const auto* clip = clip_id ? document.find_animation_clip(*clip_id) : nullptr;
  if (!clip) {
    if (failed_)
      failed_(QStringLiteral("%1 is not on the Timeline yet. Double-click it to place it, then Play it.")
                  .arg(text_of(source->name)));
    return;
  }
  auto& timeline = editor_.timeline;
  const auto preview = timeline.preview_timeline();
  restore_preview_ = timeline.preview_playback();
  restore_loop_ = timeline.loop_playback();
  restore_start_ = preview.playback_start;
  restore_end_ = preview.playback_end;
  // The transport plays the clip's frames: on repeat over one cycle when Loop is on, where the
  // last frame is the first again; once, to the last frame, when it is off.
  const auto& scene = timeline.active_timeline();
  const int first = std::clamp(static_cast<int>(std::floor(clip->start)), scene.playback_start, scene.playback_end);
  const int last = std::clamp(static_cast<int>(std::ceil(clip->end)) - (source->loop ? 1 : 0), first,
                              scene.playback_end);
  playing_ = id;
  (void)timeline.set_preview_range(first, last);
  (void)timeline.set_preview_playback(true);
  (void)timeline.set_loop_playback(source->loop);
  (void)timeline.set_current_frame(first);
  (void)timeline.set_playing(true);
  playback_watch_->start();
  rebuild_rows();
  if (changed_) changed_();
}

void CharacterActionsControls::stop_playing() {
  if (!playing_) return;
  playing_.reset();
  playback_watch_->stop();
  auto& timeline = editor_.timeline;
  (void)timeline.set_playing(false);
  (void)timeline.set_preview_range(restore_start_, restore_end_);
  (void)timeline.set_preview_playback(restore_preview_);
  (void)timeline.set_loop_playback(restore_loop_);
}

void CharacterActionsControls::row_menu(const core::Uuid& id, QWidget* anchor) {
  const auto* source = editor_.session.document().find_animation_source(id);
  if (!source) return;
  QMenu menu(this);
  const auto* rename = menu.addAction(QStringLiteral("Rename…"));
  const auto* remove = menu.addAction(QStringLiteral("Remove from Character"));
  const auto* chosen = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
  if (chosen == rename) {
    const auto name = prompt_text(this, QStringLiteral("Rename Action"), QStringLiteral("Name"), text_of(source->name),
                                  QStringLiteral("Rename"));
    if (name && !name->trimmed().isEmpty())
      after(editor_.timeline.rename_animation_source(id, name->trimmed().toStdString()));
  } else if (chosen == remove) {
    if (playing_ == id) stop_playing();
    after(editor_.timeline.assign_animation_sources({id}, std::nullopt));
  }
}

void CharacterActionsControls::after(const core::ActionResult& result) {
  if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
  if (changed_) changed_();
  refresh();
}

}  // namespace vecto::ui::windows
