#include "animation_clip_events_controls.hpp"

#include "../numeric_field_factory.hpp"
#include "attribute_group_header.hpp"
#include "attribute_help.hpp"
#include "attribute_list_row.hpp"
#include "mixed_value_widgets.hpp"
#include "product_dialog.hpp"
#include "ui_icons.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QApplication>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>

namespace vecto::ui::windows {
namespace {

std::vector<core::Uuid>& selection() {
  static std::vector<core::Uuid> ids;
  return ids;
}

QString text_of(const std::string& text) { return QString::fromStdString(text); }

// A frame as typed: whole frames without decimals.
QString frame_text(double frame) {
  return std::abs(frame - std::round(frame)) < 1e-6 ? QString::number(static_cast<long long>(std::llround(frame)))
                                                    : QString::number(frame, 'f', 1);
}

// What a row shows; a change rebuilds the rows.
QString row_signature(const core::AnimationEvent& event) {
  return QStringLiteral("%1|%2|%3|%4")
      .arg(text_of(event.id.text()), text_of(event.name), text_of(event.text), frame_text(event.frame));
}

bool selected(const core::Uuid& id) { return std::ranges::find(selection(), id) != selection().end(); }

}  // namespace

const std::vector<core::Uuid>& selected_animation_events() noexcept { return selection(); }

AnimationClipEventsControls::AnimationClipEventsControls(core::EditorServices& editor, std::function<void()> changed,
                                                         std::function<void(QString)> failed, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("animation.events"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(6);
  auto* title = new AttributeGroupTitle(QStringLiteral("Events"), this);
  bind_attribute_help(title, QStringLiteral("animation.event.list"));
  layout->addWidget(title);

  auto* rows = new QWidget(this);
  rows_layout_ = new QVBoxLayout(rows);
  rows_layout_->setContentsMargins(0, 0, 0, 0);
  rows_layout_->setSpacing(2);
  layout->addWidget(rows);

  empty_ = new QLabel(QStringLiteral("No events. Add Event puts one at the playhead; Events from Markers turns the "
                                     "ruler markers inside this clip into events."), this);
  empty_->setObjectName(QStringLiteral("animation.event.empty"));
  empty_->setWordWrap(true);
  empty_->setForegroundRole(QPalette::PlaceholderText);
  layout->addWidget(empty_);

  // The fields edit every selected event; each finished edit is one undo step.
  fields_ = new QWidget(this);
  auto* fields_layout = new QVBoxLayout(fields_);
  fields_layout->setContentsMargins(0, 0, 0, 0);
  fields_layout->setSpacing(6);
  const auto numeric = [&](const QString& title, const QString& name, const ui::NumericFieldSpec& spec, bool* dirty,
                           std::function<core::AnimationEventEdit(double)> make) {
    auto* row = ui::make_numeric_field(title, 0, spec, fields_);
    auto* field = row->editor();
    bind_attribute_help(field, name);
    connect(field, &QDoubleSpinBox::valueChanged, this, [this, dirty] {
      if (!refreshing_) *dirty = true;
    });
    const auto commit = [this, field, dirty, make] {
      if (refreshing_ || !*dirty) return;
      *dirty = false;
      edit(make(field->value()));
    };
    connect(field, &QDoubleSpinBox::editingFinished, this, commit);
    field->setStepFinishedCallback(commit);
    field->setEditingCanceledCallback([this] { refresh_fields(); });
    return std::pair{row, field};
  };
  auto [frame_row, frame] = numeric(QStringLiteral("Frame"), QStringLiteral("animation.event.frame"),
      {.object_name = QStringLiteral("animation.event.frame"), .minimum = -1000000, .maximum = 1000000,
       .decimals = 2, .step = 1, .fine = 0.1, .keyboard_tracking = false},
      &frame_dirty_, [](double value) {
        core::AnimationEventEdit change;
        change.frame = value;
        return change;
      });
  frame_ = frame;
  fields_layout->addWidget(frame_row);

  auto* pair = new QWidget(fields_);
  auto* pair_layout = new QHBoxLayout(pair);
  pair_layout->setContentsMargins(0, 0, 0, 0);
  pair_layout->setSpacing(6);
  auto [integer_row, integer] = numeric(QStringLiteral("Integer"), QStringLiteral("animation.event.integer"),
      {.object_name = QStringLiteral("animation.event.integer"),
       .minimum = static_cast<double>(std::numeric_limits<std::int32_t>::min()),
       .maximum = static_cast<double>(std::numeric_limits<std::int32_t>::max()), .decimals = 0, .step = 1,
       .keyboard_tracking = false},
      &integer_dirty_, [](double value) {
        core::AnimationEventEdit change;
        change.integer = static_cast<std::int32_t>(std::llround(value));
        return change;
      });
  integer_ = integer;
  pair_layout->addWidget(integer_row, 1);
  auto [number_row, number] = numeric(QStringLiteral("Number"), QStringLiteral("animation.event.number"),
      {.object_name = QStringLiteral("animation.event.number"),
       // Wide enough for any payload a game needs, narrow enough to keep the field's width.
       .minimum = -1e9, .maximum = 1e9, .decimals = 3, .step = 1, .fine = 0.1,
       .keyboard_tracking = false},
      &number_dirty_, [](double value) {
        core::AnimationEventEdit change;
        change.number = value;
        return change;
      });
  number_ = number;
  pair_layout->addWidget(number_row, 1);
  fields_layout->addWidget(pair);

  auto* form = new QFormLayout;
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  text_ = new QLineEdit(fields_);
  text_->setObjectName(QStringLiteral("animation.event.text"));
  text_->setAccessibleName(QStringLiteral("Event text"));
  bind_attribute_help(text_, QStringLiteral("animation.event.text"));
  form->addRow(QStringLiteral("Text"), text_);
  fields_layout->addLayout(form);
  connect(text_, &QLineEdit::editingFinished, this, [this] { commit_text(); });
  layout->addWidget(fields_);

  auto* buttons = new QWidget(this);
  auto* buttons_layout = new QHBoxLayout(buttons);
  buttons_layout->setContentsMargins(0, 0, 0, 0);
  buttons_layout->setSpacing(6);
  const auto button = [&](const QString& text, const QString& name) {
    auto* created = new QPushButton(text, buttons);
    created->setObjectName(name);
    bind_attribute_help(created, name);
    buttons_layout->addWidget(created, 1);
    return created;
  };
  add_ = button(QStringLiteral("Add Event"), QStringLiteral("animation.event.add"));
  from_markers_ = button(QStringLiteral("Events from Markers"), QStringLiteral("animation.event.from_markers"));
  layout->addWidget(buttons);
  connect(add_, &QPushButton::clicked, this, [this] {
    const auto& document = editor_.session.document();
    const auto* clip = clip_ ? document.find_animation_clip(*clip_) : nullptr;
    const auto* found = source();
    if (!clip || !found) return;
    // The playhead's frame of this clip, in the Action's frames.
    const double at = core::animation_clip_source_time(*clip, editor_.timeline.current_frame());
    core::AnimationEvent event;
    event.name = "Event";
    event.frame = std::clamp(at, found->range_start, found->range_end);
    core::Uuid created;
    const auto result = editor_.timeline.add_animation_event(found->id, std::move(event), &created);
    if (result.ok) {
      selection() = {created};
      active_ = created;
    }
    after(result);
  });
  connect(from_markers_, &QPushButton::clicked, this, [this] {
    if (!clip_) return;
    std::vector<core::Uuid> created;
    const auto result = editor_.timeline.animation_events_from_markers(*clip_, &created);
    if (result.ok) {
      selection() = created;
      active_ = created.empty() ? std::nullopt : std::optional{created.front()};
    }
    after(result);
  });
  hide();
}

const core::AnimationSource* AnimationClipEventsControls::source() const {
  return source_ ? editor_.session.document().find_animation_source(*source_) : nullptr;
}

void AnimationClipEventsControls::refresh(const std::vector<core::Uuid>& clips) {
  const auto& document = editor_.session.document();
  const auto* clip = clips.size() == 1 ? document.find_animation_clip(clips.front()) : nullptr;
  const auto* found = clip ? document.find_animation_source(clip->source) : nullptr;
  if (!found) {
    clip_.reset();
    source_.reset();
    active_.reset();
    selection().clear();
    hide();
    return;
  }
  if (source_ != found->id) {
    selection().clear();
    active_.reset();
    // Another Action's rows always go, even when both have none to show.
    shown_ = QStringList{QStringLiteral("rebuild")};
  }
  clip_ = clip->id;
  source_ = found->id;
  rebuild_rows();
  refresh_fields();
  show();
}

void AnimationClipEventsControls::rebuild_rows() {
  const auto* found = source();
  if (!found) return;
  // Selections of events that are gone are dropped.
  std::erase_if(selection(), [&](const core::Uuid& id) {
    return std::ranges::find(found->events, id, &core::AnimationEvent::id) == found->events.end();
  });
  if (active_ && !selected(*active_)) active_.reset();
  QStringList signature;
  for (const auto& event : found->events) signature << row_signature(event);
  if (signature != shown_) {
    shown_ = signature;
    // Rows go later: a row's own button may be what changed the list.
    for (const auto& row : rows_) {
      rows_layout_->removeWidget(row.row);
      row.row->hide();
      row.row->deleteLater();
    }
    rows_.clear();
    for (const auto& event : found->events) add_row(event);
  }
  for (const auto& row : rows_) {
    const bool on = selected(row.event);
    row.row->set_selected(on);
    row.row->set_active(active_ == row.event);
    if (auto* name = row.row->findChild<QLabel*>(QStringLiteral("animation.event.name")))
      name->setForegroundRole(on ? QPalette::HighlightedText : QPalette::WindowText);
  }
  empty_->setVisible(found->events.empty());
}

void AnimationClipEventsControls::add_row(const core::AnimationEvent& event) {
  const auto id = event.id;
  const auto name = text_of(event.name);
  auto* row = new AttributeListRow(QColor(), QColor(),
                                   [this, id](Qt::KeyboardModifiers modifiers) { press_row(id, modifiers); },
                                   rows_layout_->parentWidget());
  row->setObjectName(QStringLiteral("animation.event"));
  row->setAccessibleName(QStringLiteral("Event %1").arg(name));
  row->setMinimumHeight(28);
  // The row's Selection colour shows through its labels, and its button sits flat until hovered.
  row->setStyleSheet(QStringLiteral("QLabel { background: transparent; }"
                                    "QToolButton:!hover:!pressed { background: transparent; border-color: transparent; }"));
  bind_attribute_help(row, QStringLiteral("animation.event"));
  auto* line = new QHBoxLayout(row);
  line->setContentsMargins(6, 2, 4, 2);
  line->setSpacing(6);

  auto* label = new QLabel(name, row);
  label->setObjectName(QStringLiteral("animation.event.name"));
  auto font = label->font();
  font.setBold(true);
  label->setFont(font);
  line->addWidget(label);

  auto* detail = new QLabel(text_of(event.text), row);
  detail->setObjectName(QStringLiteral("animation.event.detail"));
  detail->setForegroundRole(QPalette::PlaceholderText);
  // A narrow panel clips the text rather than widening the section.
  detail->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  line->addWidget(detail, 1);

  auto* frame = new QLabel(frame_text(event.frame), row);
  frame->setObjectName(QStringLiteral("animation.event.frame_label"));
  frame->setForegroundRole(QPalette::PlaceholderText);
  line->addWidget(frame);

  auto* more = new QToolButton(row);
  more->setObjectName(QStringLiteral("animation.event.menu"));
  set_icon_button(more, u"ellipsis", QString(), {16, 16});
  more->setFixedSize(24, 24);
  more->setAutoRaise(true);
  more->setAccessibleName(QStringLiteral("%1 commands").arg(name));
  bind_attribute_help(more, QStringLiteral("animation.event.menu"));
  connect(more, &QToolButton::clicked, this, [this, id, more] { row_menu(id, more); });
  line->addWidget(more);

  rows_.push_back({id, row});
  rows_layout_->addWidget(row);
}

void AnimationClipEventsControls::commit_text() {
  if (refreshing_ || !text_->isModified()) return;
  text_->setModified(false);
  core::AnimationEventEdit change;
  change.text = text_->text().toStdString();
  edit(change);
}

void AnimationClipEventsControls::press_row(const core::Uuid& id, Qt::KeyboardModifiers modifiers) {
  // A typed text belongs to the events it was typed for (rows take no focus), and a focused field
  // keeps its text through a refresh, so the fields give up focus before the selection changes.
  commit_text();
  if (auto* focused = QApplication::focusWidget(); focused && fields_->isAncestorOf(focused)) focused->clearFocus();
  auto& ids = selection();
  if (modifiers.testFlag(Qt::ControlModifier)) {
    if (!std::erase(ids, id)) ids.push_back(id);
  } else if (modifiers.testFlag(Qt::ShiftModifier) && active_) {
    // From the active row to this one, in list order.
    const auto at = [&](const core::Uuid& event) { return std::ranges::find(rows_, event, &Row::event) - rows_.begin(); };
    const auto from = at(*active_);
    const auto to = at(id);
    const auto low = std::min(from, to);
    const auto high = std::max(from, to);
    ids.clear();
    for (auto index = low; index <= high && index < static_cast<std::ptrdiff_t>(rows_.size()); ++index)
      ids.push_back(rows_[static_cast<std::size_t>(index)].event);
  } else {
    ids = {id};
  }
  active_ = selected(id) ? std::optional{id} : std::nullopt;
  rebuild_rows();
  refresh_fields();
  selection_changed();
}

std::vector<core::Uuid> AnimationClipEventsControls::acted_on(const core::Uuid& id) const {
  return selected(id) ? selection() : std::vector{id};
}

void AnimationClipEventsControls::row_menu(const core::Uuid& id, QWidget* anchor) {
  const auto* found = source();
  if (!found) return;
  const auto event = std::ranges::find(found->events, id, &core::AnimationEvent::id);
  if (event == found->events.end()) return;
  const auto source_id = found->id;
  const auto ids = acted_on(id);
  const auto current = text_of(event->name);
  QMenu menu(this);
  const auto* rename = menu.addAction(QStringLiteral("Rename…"));
  const auto* remove = menu.addAction(QStringLiteral("Delete"));
  const auto* chosen = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
  if (chosen == rename) {
    const auto heading = ids.size() == 1 ? QStringLiteral("Rename Event") : QStringLiteral("Rename Events");
    const auto name = prompt_text(this, heading, QStringLiteral("Name"), current, QStringLiteral("Rename"));
    if (!name || name->trimmed().isEmpty()) return;
    core::AnimationEventEdit change;
    change.name = name->trimmed().toStdString();
    after(editor_.timeline.edit_animation_events(source_id, ids, change));
  } else if (chosen == remove) {
    after(editor_.timeline.delete_animation_events(source_id, ids));
  }
}

void AnimationClipEventsControls::refresh_fields() {
  const auto* found = source();
  std::vector<const core::AnimationEvent*> events;
  if (found)
    for (const auto& event : found->events)
      if (selected(event.id)) events.push_back(&event);
  fields_->setVisible(!events.empty());
  if (events.empty()) return;
  refreshing_ = true;
  frame_dirty_ = integer_dirty_ = number_dirty_ = false;
  const auto* first = events.front();
  const auto all = [&](const auto& read) {
    return std::ranges::all_of(events, [&](const auto* event) { return read(*event) == read(*first); });
  };
  {
    const QSignalBlocker block(frame_);
    frame_->setRange(found->range_start, found->range_end);
  }
  // A mixed field shows the dash, which the shared helper draws at the field's minimum.
  const auto show = [](ui::ScrubbableDoubleSpinBox& field, bool mixed, double value) {
    set_numeric_mixed(field, mixed, mixed ? std::nullopt : std::optional{value});
  };
  show(*frame_, !all([](const auto& e) { return e.frame; }), first->frame);
  show(*integer_, !all([](const auto& e) { return e.integer; }), static_cast<double>(first->integer));
  show(*number_, !all([](const auto& e) { return e.number; }), first->number);
  if (!text_->hasFocus()) {
    const bool mixed = !all([](const auto& e) { return e.text; });
    text_->setText(mixed ? QString() : text_of(first->text));
    // A dash until changed, as the mixed numeric fields.
    text_->setPlaceholderText(mixed ? QString(QChar(0x2014)) : QString());
    text_->setModified(false);
  }
  refreshing_ = false;
}

void AnimationClipEventsControls::edit(const core::AnimationEventEdit& change) {
  if (!source_ || selection().empty()) return;
  after(editor_.timeline.edit_animation_events(*source_, selection(), change));
}

void AnimationClipEventsControls::after(const core::ActionResult& result) {
  if (!result.ok && failed_) failed_(QString::fromStdString(result.message));
  if (changed_) changed_();
  rebuild_rows();
  refresh_fields();
}

void AnimationClipEventsControls::selection_changed() {
  // The Clips lanes read the selection when they paint.
  if (changed_) changed_();
}

}  // namespace vecto::ui::windows
