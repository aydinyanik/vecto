#include "storyboard_shot_flyout.hpp"

#include "attribute_help.hpp"
#include "attribute_tabs.hpp"
#include "attribute_tooltips.hpp"
#include "storyboard_card.hpp"
#include "storyboard_voice.hpp"
#include "storyboard_voice_preview.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/storyboard_voice.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/artboard_composition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QEvent>
#include <QtCore/QSignalBlocker>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtCore/QSettings>
#include <QtWidgets/QFrame>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLayout>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidgetAction>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

constexpr int kLabelWidth = 64;
constexpr int kPanelWidth = 520;
constexpr int kStopsBeforeGroups = 4;  // name, start, end, length

QString text_of(std::string_view value) {
  return QString::fromUtf8(value.data(), qsizetype(value.size()));
}

// The help ID of a detail group's chips: StoryboardShotSize, StoryboardShotFraming, ...
QString group_help_id(std::size_t group) {
  auto label = text_of(core::kShotDetailGroups[group].label);
  label.remove(QLatin1Char(' '));
  if (label == QStringLiteral("ShotSize")) label = QStringLiteral("Size");
  return QStringLiteral("StoryboardShot") + label;
}

QFrame* separator(QWidget* parent) {
  auto* line = new QFrame(parent);
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Plain);
  line->setEnabled(false);
  return line;
}

}  // namespace

// Lays chips out left to right, wrapping onto further lines when the row is full.
class ChipFlow final : public QLayout {
 public:
  explicit ChipFlow(QWidget* parent) : QLayout(parent) {
    setContentsMargins(0, 0, 0, 0);
    setSpacing(2);
  }
  ~ChipFlow() override {
    while (auto* item = takeAt(0)) delete item;
  }
  void addItem(QLayoutItem* item) override { items_.push_back(item); }
  int count() const override { return int(items_.size()); }
  QLayoutItem* itemAt(int index) const override {
    return index >= 0 && index < count() ? items_[std::size_t(index)] : nullptr;
  }
  QLayoutItem* takeAt(int index) override {
    if (index < 0 || index >= count()) return nullptr;
    auto* item = items_[std::size_t(index)];
    items_.erase(items_.begin() + index);
    return item;
  }
  Qt::Orientations expandingDirections() const override { return {}; }
  bool hasHeightForWidth() const override { return true; }
  int heightForWidth(int width) const override { return arrange(QRect(0, 0, width, 0), false); }
  void setGeometry(const QRect& rect) override {
    QLayout::setGeometry(rect);
    arrange(rect, true);
  }
  QSize sizeHint() const override { return minimumSize(); }
  QSize minimumSize() const override {
    QSize size;
    for (const auto* item : items_) size = size.expandedTo(item->minimumSize());
    return size;
  }

 private:
  int arrange(const QRect& rect, bool apply) const {
    int x = rect.x();
    int y = rect.y();
    int line = 0;
    for (auto* item : items_) {
      const auto hint = item->sizeHint();
      if (x + hint.width() > rect.right() + 1 && x > rect.x()) {
        x = rect.x();
        y += line + spacing();
        line = 0;
      }
      if (apply) item->setGeometry(QRect(QPoint(x, y), hint));
      x += hint.width() + spacing();
      line = std::max(line, hint.height());
    }
    return y + line - rect.y();
  }
  std::vector<QLayoutItem*> items_;
};

StoryboardShotFlyout::StoryboardShotFlyout(core::EditorServices& editor, QWidget* owner)
    : QObject(owner), editor_(editor), owner_(owner) {
  build();
}

StoryboardShotFlyout::~StoryboardShotFlyout() = default;

double StoryboardShotFlyout::fps() const {
  const auto& document = editor_.session.document();
  const auto* board = shots_.empty() ? nullptr : document.owning_artboard(shots_.front());
  return board ? document.timeline(board->id).fps : document.timeline().fps;
}

void StoryboardShotFlyout::build() {
  menu_ = new QMenu(owner_);
  menu_->setObjectName(QStringLiteral("StoryboardShotFlyout"));
  auto* panel = new QWidget(menu_);
  panel_ = panel;
  panel->setObjectName(QStringLiteral("StoryboardShotPanel"));
  panel->setFixedWidth(kPanelWidth);  // chip rows wrap at this width
  auto* layout = new QVBoxLayout(panel);
  layout->setContentsMargins(10, 8, 10, 10);
  layout->setSpacing(6);

  // Name.
  auto* name_row = new QHBoxLayout;
  name_ = new QLineEdit(panel);
  auto heading_font = name_->font();
  heading_font.setBold(true);
  name_->setObjectName(QStringLiteral("StoryboardShotName"));
  name_->setAccessibleName(QStringLiteral("Shot name"));
  name_->setFont(heading_font);
  name_->setToolTip(attribute_tooltip(name_->objectName()));
  bind_attribute_help(name_, name_->objectName());
  name_row->addWidget(name_, 1);
  layout->addLayout(name_row);

  // Timing, in the Storyboard's time format; the fields hold frames.
  auto* timing_row = new QHBoxLayout;
  timing_row->setSpacing(6);
  const auto time_field = [&](const char* id, const QString& label, const QString& accessible) {
    auto* field = new vecto::ui::ScrubbableDoubleSpinBox(panel);
    field->setObjectName(QString::fromLatin1(id));
    field->setAccessibleName(accessible);
    field->setFieldLabel(label);
    field->setDecimals(0);
    field->setRange(-10000000, 10000000);
    field->setSingleStep(1);
    field->setScrubStep(1);
    field->setTextFormat(
        [this](double frames) {
          const auto display = storyboard_time_display();
          if (display.format == StoryboardTimeFormat::frames) return QString::number(std::llround(frames));
          return storyboard_time_text(frames / fps(), fps(), display.format);
        },
        [this](const QString& text) -> std::optional<double> {
          const auto seconds = storyboard_time_value(text, fps(), storyboard_time_display().format);
          if (!seconds) return std::nullopt;
          return std::round(*seconds * fps());
        });
    field->setToolTip(attribute_tooltip(field->objectName()));
    bind_attribute_help(field, field->objectName());
    timing_row->addWidget(field, 1);
    return field;
  };
  start_ = time_field("StoryboardShotStart", QStringLiteral("Start"), QStringLiteral("Shot start"));
  end_ = time_field("StoryboardShotEnd", QStringLiteral("End"), QStringLiteral("Shot end, its last frame"));
  length_ = time_field("StoryboardShotLength", QStringLiteral("Length"), QStringLiteral("Shot length"));
  length_->setRange(1, 10000000);
  // Several shots of different lengths show "Mixed" until a length is typed or scrubbed.
  length_->setTextFormat(
      [this](double frames) {
        if (length_mixed_) return QStringLiteral("Mixed");
        const auto display = storyboard_time_display();
        if (display.format == StoryboardTimeFormat::frames) return QString::number(std::llround(frames));
        return storyboard_time_text(frames / fps(), fps(), display.format);
      },
      [this](const QString& text) -> std::optional<double> {
        const auto seconds = storyboard_time_value(text, fps(), storyboard_time_display().format);
        if (!seconds) return std::nullopt;
        return std::round(*seconds * fps());
      });
  connect(start_, &QDoubleSpinBox::valueChanged, this, [this] { updateTiming(0); });
  connect(end_, &QDoubleSpinBox::valueChanged, this, [this] { updateTiming(1); });
  connect(length_, &QDoubleSpinBox::valueChanged, this, [this] { updateTiming(2); });
  layout->addLayout(timing_row);

  layout->addWidget(separator(panel));

  // Camera: one row per group, a dim label and compact chips with the short names; the
  // full names are the tooltips. Lens, Focus, Speed and Transition sit under More.
  const auto chip_row = [&](QGridLayout* grid, std::size_t group) {
    const auto& spec = core::kShotDetailGroups[group];
    const int row = grid->rowCount();
    auto* title = new QLabel(text_of(spec.label), grid->parentWidget());
    title->setEnabled(false);  // the theme's dimmed text
    title->setFixedWidth(kLabelWidth);
    group_titles_[group] = title;
    grid->addWidget(title, row, 0, Qt::AlignLeft | Qt::AlignTop);
    auto* chips = new QWidget(grid->parentWidget());
    auto* flow = new ChipFlow(chips);
    std::vector<QWidget*> stop;
    for (std::size_t i = 0; i < spec.choices.size(); ++i) {
      const auto& choice = spec.choices[i];
      auto* chip = new QToolButton(chips);
      chip->setText(text_of(choice.abbreviation));
      chip->setObjectName(group_help_id(group) + QStringLiteral("_") + text_of(choice.token));
      chip->setCheckable(true);
      chip->setAutoRaise(true);
      chip->setAccessibleName(text_of(spec.label) + QStringLiteral(": ") + text_of(choice.label));
      chip->setToolTip(text_of(choice.description));
      bind_attribute_help(chip, group_help_id(group));
      chip->setFocusPolicy(Qt::StrongFocus);
      const auto value = std::uint8_t(i + 1);
      connect(chip, &QToolButton::clicked, this, [this, group, value] { pick(group, value); });
      chip->installEventFilter(this);
      flow->addWidget(chip);
      chips_[group].push_back({chip, value});
      stop.push_back(chip);
    }
    grid->addWidget(chips, row, 1);
    chip_rows_.push_back({chips, flow});
    stops_.push_back(std::move(stop));
  };
  // Two subtabs in the Inspector's style: the camera, and the lens, speed and transition.
  // Both pages keep the taller page's height, so switching never resizes the popup.
  using core::ShotDetail;
  tabs_ = new AttributeTabs(panel);
  tabs_->setAccessibleName(QStringLiteral("Shot settings pages"));
  bind_attribute_help(tabs_->tabBar(), QStringLiteral("StoryboardShotTabs"));
  const auto page = [&](const QString& title, const QString& tip, std::initializer_list<ShotDetail> groups) {
    auto* widget = new QWidget(tabs_);
    auto* grid = new QGridLayout(widget);
    grid->setContentsMargins(0, 4, 0, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(2);
    grid->setColumnStretch(1, 1);
    for (const auto group : groups) chip_row(grid, std::size_t(group));
    grid->setRowStretch(grid->rowCount(), 1);
    const int index = tabs_->addTab(widget, title);
    tabs_->setTabToolTip(index, tip);
  };
  page(QStringLiteral("Camera"), QStringLiteral("Shot Size, Framing, Angle, Movement, Equipment and Direction"),
       {ShotDetail::size, ShotDetail::framing, ShotDetail::angle, ShotDetail::movement, ShotDetail::equipment,
        ShotDetail::direction});
  page(QStringLiteral("Lens && Edit"), QStringLiteral("Lens, Focus, Speed and Transition"),  // "&&" shows one "&"
       {ShotDetail::lens, ShotDetail::focus, ShotDetail::speed, ShotDetail::transition});
  layout->addWidget(tabs_);
  tabs_->setCurrentIndex(std::clamp(QSettings().value(QStringLiteral("storyboard/flyoutTab"), 0).toInt(), 0, 1));
  connect(tabs_, &QTabWidget::currentChanged, this, [this](int index) {
    if (!loading_) QSettings().setValue(QStringLiteral("storyboard/flyoutTab"), index);
  });
  layout->addWidget(separator(panel));

  // Action and Dialogue, labelled like the camera rows.
  auto* text_grid = new QGridLayout;
  text_grid->setHorizontalSpacing(8);
  text_grid->setVerticalSpacing(4);
  text_grid->setColumnStretch(1, 1);
  const auto text_box = [&](const char* id, const QString& label, const QString& placeholder, int lines) {
    const int row = text_grid->rowCount();
    auto* title = new QLabel(label, panel);
    title->setEnabled(false);
    title->setFixedWidth(kLabelWidth);
    text_grid->addWidget(title, row, 0, Qt::AlignLeft | Qt::AlignTop);
    auto* box = new QPlainTextEdit(panel);
    box->setObjectName(QString::fromLatin1(id));
    box->setAccessibleName(QStringLiteral("Shot ") + label.toLower());
    box->setPlaceholderText(placeholder);
    box->setTabChangesFocus(true);
    box->setFixedHeight(QFontMetrics(box->font()).lineSpacing() * lines + 14);
    box->setToolTip(attribute_tooltip(box->objectName()));
    bind_attribute_help(box, box->objectName());
    text_grid->addWidget(box, row, 1);
    return box;
  };
  action_ = text_box("StoryboardShotAction", QStringLiteral("Action"), QStringLiteral("What happens in the shot"), 2);
  dialogue_ = text_box("StoryboardShotDialogue", QStringLiteral("Dialogue"), QStringLiteral("What is said"), 2);
  {
    // Voice: who speaks the Dialogue when the Storyboard generates voice-over.
    const int row = text_grid->rowCount();
    auto* title = new QLabel(QStringLiteral("Voice"), panel);
    title->setEnabled(false);
    title->setFixedWidth(kLabelWidth);
    text_grid->addWidget(title, row, 0, Qt::AlignLeft | Qt::AlignVCenter);
    voice_ = new QComboBox(panel);
    voice_->setObjectName(QStringLiteral("StoryboardShotVoice"));
    voice_->setAccessibleName(QStringLiteral("Shot voice"));
    voice_->addItem(QStringLiteral("None"), QString{});
    for (const auto& choice : storyboard_voice_choices()) voice_->addItem(choice.label, choice.id);
    voice_->setToolTip(attribute_tooltip(voice_->objectName()));
    bind_attribute_help(voice_, voice_->objectName());
    // Preview: speaks the Dialogue being edited with this Voice, fitted to the shot's length, and
    // plays it. Nothing changes in the document.
    voice_preview_ = new QToolButton(panel);
    voice_preview_->setObjectName(QStringLiteral("StoryboardShotVoicePreview"));
    voice_preview_->setAccessibleName(QStringLiteral("Preview voice"));
    set_icon_button(voice_preview_, u"message-circle", attribute_tooltip(voice_preview_->objectName()), {16, 16});
    bind_attribute_help(voice_preview_, voice_preview_->objectName());
    auto* voice_line = new QHBoxLayout;
    voice_line->setSpacing(4);
    voice_line->addWidget(voice_, 1);
    voice_line->addWidget(voice_preview_);
    text_grid->addLayout(voice_line, row, 1);
    voice_status_ = new QLabel(panel);
    voice_status_->setObjectName(QStringLiteral("StoryboardShotVoiceStatus"));
    voice_status_->hide();
    text_grid->addWidget(voice_status_, row + 1, 1);
    connect(voice_, &QComboBox::activated, this, [this] { if (!loading_) voice_changed_ = true; });

    preview_ = new StoryboardVoicePreview(editor_, this);
    preview_->changed = [this](const QString& status, bool alert) {
      voice_status_->setText(status);
      voice_status_->setVisible(!status.isEmpty());
      const auto color = alert ? theme_color(QColor("#E5534B"), voice_status_) : theme_color(QColor("#8E908A"), voice_status_);
      voice_status_->setStyleSheet(QStringLiteral("color: %1;").arg(color.name()));
      voice_preview_->setDown(preview_->busy());
    };
    // Generate Voice for this shot and play it: the flyout's edits apply first (as Edit Shot), so
    // the voice speaks what is shown here; then the fields take the new state.
    preview_->generated = [this] {
      load(shots_);
      if (!isOpen()) {
        if (committed) committed({true, {}});
        return;
      }
      held_notice_ = core::ActionResult{true, {}};
    };
    connect(voice_preview_, &QToolButton::clicked, this, [this] {
      if (shots_.size() != 1) return;
      if (!preview_->busy()) {
        commit(true);
        load(shots_);
      }
      preview_->toggle(shots_.front(), owner_ ? owner_.data() : nullptr);
    });
  }
  layout->addLayout(text_grid);
  connect(action_, &QPlainTextEdit::textChanged, this, [this] { if (!loading_) action_changed_ = true; });
  connect(dialogue_, &QPlainTextEdit::textChanged, this, [this] { if (!loading_) dialogue_changed_ = true; });

  // Tab stops: name, the three timing fields, the chip groups, Action, Dialogue.
  stops_.insert(stops_.begin(), {{name_}, {start_}, {end_}, {length_}});
  stops_.push_back({action_});
  stops_.push_back({dialogue_});
  stops_.push_back({voice_});
  for (auto* widget : {static_cast<QWidget*>(name_), static_cast<QWidget*>(start_), static_cast<QWidget*>(end_),
                       static_cast<QWidget*>(length_), static_cast<QWidget*>(action_),
                       static_cast<QWidget*>(dialogue_), static_cast<QWidget*>(voice_)})
    widget->installEventFilter(this);
  for (auto* field : {start_, end_, length_})
    if (auto* line = field->findChild<QLineEdit*>()) line->installEventFilter(this);
  menu_->installEventFilter(this);

  host_action_ = new QWidgetAction(menu_);
  host_action_->setDefaultWidget(panel);
  menu_->addAction(host_action_);
  connect(menu_, &QMenu::aboutToHide, this, [this] {
    // Changes made while open (the voice button) are reported now, once.
    if (auto held = std::exchange(held_notice_, std::nullopt); held && committed) committed(*held);
    if (!std::exchange(discard_, false)) commit();
  });
  // Style the many chips now, not on the first open.
  menu_->ensurePolished();
  panel->ensurePolished();
  for (auto* child : panel->findChildren<QWidget*>()) child->ensurePolished();
  // Each chip row is exactly as tall as its wrapped chips at the panel's width.
  const auto margins = layout->contentsMargins();
  const int chip_width = kPanelWidth - margins.left() - margins.right() - kLabelWidth - 8;
  for (const auto& [chips, flow] : chip_rows_) chips->setFixedHeight(flow->heightForWidth(chip_width));
  panel->adjustSize();
}

bool StoryboardShotFlyout::isOpen() const { return menu_ && menu_->isVisible(); }

void StoryboardShotFlyout::fitToContent() {
  if (!panel_ || !host_action_) return;
  panel_->adjustSize();
  // The menu measures its widget once; adding the action again makes it measure the new
  // height, so the popup grows and shrinks with More, also when it opens again.
  auto* focused = QApplication::focusWidget();
  menu_->removeAction(host_action_);
  menu_->addAction(host_action_);
  menu_->adjustSize();
  if (focused && panel_->isAncestorOf(focused)) focused->setFocus(Qt::OtherFocusReason);
}

void StoryboardShotFlyout::open(const std::vector<core::Uuid>& shots, StoryboardFlyoutSection section,
                                QPoint global) {
  if (isOpen()) {
    commit();
  }
  load(shots);
  if (!isOpen()) {
    fitToContent();
    menu_->popup(global);
  }
  focus(section);
}

void StoryboardShotFlyout::load(const std::vector<core::Uuid>& shots) {
  const auto& document = editor_.session.document();
  std::vector<core::Uuid> valid;
  for (const auto& shot : shots)
    if (const auto* group = document.find_group(shot); group && group->composition) valid.push_back(shot);
  if (valid.empty()) return;
  shots_ = std::move(valid);
  const double rate = fps();
  loading_ = true;
  loaded_.clear();
  for (const auto& shot : shots_) {
    const auto& timing = *document.find_group(shot)->composition;
    Loaded values;
    values.name = std::string(document.name_of(shot));
    values.action = timing.action;
    values.dialogue = timing.dialogue;
    values.voice = timing.voice;
    values.details = timing.details;
    values.start = std::llround(timing.in_seconds * rate);
    values.end = std::max(values.start, std::llround(timing.out_seconds * rate) - 1);
    loaded_.push_back(std::move(values));
  }
  const auto& first = loaded_.front();
  const bool single = shots_.size() == 1;
  const auto same = [&](auto member) {
    return std::ranges::all_of(loaded_, [&](const Loaded& each) { return each.*member == first.*member; });
  };
  picked_ = {};
  length_changed_ = false;
  action_changed_ = false;
  dialogue_changed_ = false;
  voice_changed_ = false;

  // Name and start/end belong to one shot.
  name_->setEnabled(single);
  voice_preview_->setEnabled(single);  // generates and plays one shot's voice
  name_->setText(single ? QString::fromStdString(first.name) : QString{});
  name_->setPlaceholderText(single ? QString{} : QStringLiteral("%1 shots").arg(shots_.size()));
  start_->setEnabled(single);
  end_->setEnabled(single);
  {
    const QSignalBlocker block_start(start_), block_end(end_), block_length(length_);
    const auto length = [](const Loaded& each) { return each.end - each.start + 1; };
    length_mixed_ = !std::ranges::all_of(loaded_, [&](const Loaded& each) { return length(each) == length(first); });
    start_->setValue(double(first.start));
    end_->setValue(double(first.end));
    length_->setValue(double(length(first)));
    // The time format may have changed since the fields last drew.
    for (auto* field : {start_, end_, length_}) field->refreshText();
  }
  // A group the shots disagree on shows no choice and says so in its title.
  for (std::size_t group = 0; group < core::kShotDetailCount; ++group) {
    const bool agreed = std::ranges::all_of(loaded_, [&](const Loaded& each) {
      return each.details[group] == first.details[group];
    });
    details_[group] = agreed ? first.details[group] : std::uint8_t{0};
    for (const auto& chip : chips_[group]) chip.button->setChecked(details_[group] == chip.value);
    // A group the selected shots disagree on: an italic label, saying why in its tooltip.
    auto font = group_titles_[group]->font();
    font.setItalic(!agreed);
    group_titles_[group]->setFont(font);
    group_titles_[group]->setToolTip(agreed ? QString{} : QStringLiteral("Mixed: the selected shots differ"));
  }
  const bool same_action = same(&Loaded::action);
  const bool same_dialogue = same(&Loaded::dialogue);
  action_->setPlainText(same_action ? QString::fromStdString(first.action) : QString{});
  action_->setPlaceholderText(same_action ? QStringLiteral("What happens in the shot") : QStringLiteral("Mixed"));
  dialogue_->setPlainText(same_dialogue ? QString::fromStdString(first.dialogue) : QString{});
  dialogue_->setPlaceholderText(same_dialogue ? QStringLiteral("What is said") : QStringLiteral("Mixed"));
  // Differing voices show "Mixed" until one is chosen.
  const int mixed = voice_->findData(QStringLiteral("\x01"));
  if (mixed >= 0) voice_->removeItem(mixed);
  if (same(&Loaded::voice)) {
    const int index = voice_->findData(QString::fromStdString(first.voice));
    voice_->setCurrentIndex(std::max(0, index));
  } else {
    voice_->insertItem(0, QStringLiteral("Mixed"), QStringLiteral("\x01"));
    voice_->setCurrentIndex(0);
  }
  loading_ = false;
  if (single && shotChanged) shotChanged(shots_.front());
}

void StoryboardShotFlyout::pick(std::size_t group, std::uint8_t value) {
  // Clicking the chosen chip clears the group.
  details_[group] = details_[group] == value ? std::uint8_t{0} : value;
  picked_[group] = true;
  for (const auto& chip : chips_[group]) chip.button->setChecked(details_[group] == chip.value);
}

void StoryboardShotFlyout::updateTiming(int changed) {
  if (loading_) return;
  length_changed_ = true;
  if (std::exchange(length_mixed_, false)) length_->refreshText();
  const QSignalBlocker block_start(start_), block_end(end_), block_length(length_);
  const double start = start_->value();
  if (changed == 2) {
    end_->setValue(start + length_->value() - 1);
  } else {
    if (end_->value() < start) end_->setValue(start);
    length_->setValue(end_->value() - start + 1);
  }
}

void StoryboardShotFlyout::commit(bool hold_notice) {
  if (shots_.empty() || loaded_.size() != shots_.size()) return;
  const auto& document = editor_.session.document();
  const double rate = fps();
  const bool single = shots_.size() == 1;
  std::vector<std::pair<core::Uuid, core::ShotEdit>> edits;
  for (std::size_t i = 0; i < shots_.size(); ++i) {
    if (!document.find_group(shots_[i])) continue;
    const auto& loaded = loaded_[i];
    core::ShotEdit edit;
    if (single) {
      const auto name = name_->text().trimmed().toStdString();
      if (!name.empty() && name != loaded.name) edit.name = name;
    }
    if (action_changed_ && action_->toPlainText().toStdString() != loaded.action)
      edit.action = action_->toPlainText().toStdString();
    if (dialogue_changed_ && dialogue_->toPlainText().toStdString() != loaded.dialogue)
      edit.dialogue = dialogue_->toPlainText().toStdString();
    if (const auto voice = voice_->currentData().toString(); voice_changed_ && voice != QStringLiteral("\x01") &&
        voice.toStdString() != loaded.voice)
      edit.voice = voice.toStdString();
    // Only the groups picked here change; the shots keep their own choice elsewhere.
    auto details = loaded.details;
    for (std::size_t group = 0; group < core::kShotDetailCount; ++group)
      if (picked_[group]) details[group] = details_[group];
    if (details != loaded.details) edit.details = details;
    if (single) {
      // A new start rolls the cut with the shot before; a new end sets the length after it.
      const auto start = std::llround(start_->value());
      const auto end = std::llround(end_->value());
      if (start != loaded.start) edit.start_seconds = double(start) / rate;
      if (end != loaded.end) edit.length_seconds = double(end - start + 1) / rate;
    } else if (length_changed_ && !length_mixed_) {
      const auto frames = std::llround(length_->value());
      if (frames != loaded.end - loaded.start + 1) edit.length_seconds = double(frames) / rate;
    }
    if (edit.name || edit.action || edit.dialogue || edit.voice || edit.details || edit.start_seconds || edit.length_seconds)
      edits.emplace_back(shots_[i], std::move(edit));
  }
  if (edits.empty()) return;
  const auto result = editor_.artboards.edit_shots(edits);
  if (hold_notice && result.ok) {
    held_notice_ = result;
    return;
  }
  if (committed) committed(result);
}

int StoryboardShotFlyout::stopOf(QWidget* widget) const {
  for (auto* each = widget; each; each = each->parentWidget())
    for (std::size_t stop = 0; stop < stops_.size(); ++stop)
      if (std::ranges::find(stops_[stop], each) != stops_[stop].end()) return int(stop);
  return -1;
}

void StoryboardShotFlyout::focusStop(int stop, int direction) {
  if (stop < 0 || stop >= int(stops_.size())) return;
  const auto& widgets = stops_[std::size_t(stop)];
  QWidget* target = widgets.front();
  // A chip group takes focus on its chosen chip.
  for (auto* widget : widgets)
    if (auto* chip = qobject_cast<QAbstractButton*>(widget); chip && chip->isChecked()) target = chip;
  // Name and start/end are disabled for several shots: go on to the next field.
  if (!target->isEnabled() || !target->isVisibleTo(menu_)) {
    focusStop(stop + direction, direction);
    return;
  }
  target->setFocus(Qt::TabFocusReason);
  if (auto* line = qobject_cast<QLineEdit*>(target)) line->selectAll();
  if (auto* field = qobject_cast<QAbstractSpinBox*>(target)) field->selectAll();
}

void StoryboardShotFlyout::focus(StoryboardFlyoutSection section) {
  switch (section) {
    case StoryboardFlyoutSection::name: focusStop(0); break;
    case StoryboardFlyoutSection::timing: focusStop(1); break;
    case StoryboardFlyoutSection::camera: focusStop(kStopsBeforeGroups); break;
    case StoryboardFlyoutSection::action: focusStop(int(stops_.size()) - 3); break;
    case StoryboardFlyoutSection::dialogue: focusStop(int(stops_.size()) - 2); break;
  }
}

void StoryboardShotFlyout::moveFocus(int step) {
  const int stop = stopOf(QApplication::focusWidget());
  const int next = stop + step;
  if (next >= 0 && next < int(stops_.size())) {
    focusStop(next, step);
    return;
  }
  // Past Voice: the next shot, from its Start. Before Name: the previous shot's Voice.
  // Several shots edited together wrap around instead.
  if (shots_.size() != 1) {
    focusStop(step > 0 ? 0 : int(stops_.size()) - 1, step);
    return;
  }
  const auto other = neighbour ? neighbour(shots_.front(), step) : std::nullopt;
  if (!other) return;
  commit();
  load({*other});
  focusStop(step > 0 ? 1 : int(stops_.size()) - 1);
}

bool StoryboardShotFlyout::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() != QEvent::KeyPress) return QObject::eventFilter(watched, event);
  const auto* key = static_cast<QKeyEvent*>(event);
  if (key->key() == Qt::Key_Escape) {
    discard_ = true;
    menu_->hide();
    return true;
  }
  if (watched == menu_) return QObject::eventFilter(watched, event);
  if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
    moveFocus(key->key() == Qt::Key_Backtab || key->modifiers().testFlag(Qt::ShiftModifier) ? -1 : 1);
    return true;
  }
  // Left and Right move between the chips of a group.
  if (auto* chip = qobject_cast<QAbstractButton*>(watched);
      chip && (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)) {
    const auto stop = stopOf(chip);
    const auto& widgets = stops_[std::size_t(stop)];
    const auto at = std::ranges::find(widgets, chip) - widgets.begin();
    const auto next = std::clamp<long>(at + (key->key() == Qt::Key_Right ? 1 : -1), 0, long(widgets.size()) - 1);
    widgets[std::size_t(next)]->setFocus(Qt::TabFocusReason);
    return true;
  }
  return QObject::eventFilter(watched, event);
}

}  // namespace vecto::ui::windows
