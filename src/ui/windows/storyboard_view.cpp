#include "storyboard_view.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "drawing_thumbnails.hpp"
#include "object_reference_picker.hpp"
#include "storyboard_card.hpp"
#include "storyboard_html.hpp"
#include "storyboard_print.hpp"
#include "storyboard_shot_flyout.hpp"
#include "storyboard_voice.hpp"
#include "depth_ai_models.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/composition_time.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QEvent>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMimeData>
#include <QtCore/QSettings>
#include <QtCore/QSignalBlocker>
#include <QtGui/QDragMoveEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtGui/QKeySequence>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QToolTip>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidgetAction>

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::ui::windows {
namespace {

constexpr std::array kCardWidths{180.0, 260.0, 380.0};
constexpr int kCardMargin = 5;
constexpr int kShotRole = Qt::UserRole;
// A shot's camera choices on the clipboard: {"<group token>": "<choice token>"}.
constexpr auto kShotSettingsMime = "application/x-vecto-shot-settings";

const core::ArtboardCompositionIntent* shot_timing(const core::Document& document, const core::Uuid& id) {
  const auto* group = document.find_group(id);
  return group && group->composition ? &*group->composition : nullptr;
}

// The source frame a shot shows `fraction` of the way through its interval (0.5: the middle).
double shot_frame(const core::Document& document, const core::Uuid& id, double fraction = 0.5) {
  const auto* timing = shot_timing(document, id);
  const auto* source = timing ? document.find_artboard(timing->source) : nullptr;
  if (!source) return 0;
  const auto& clock = source->timeline;
  // The last frame starts one frame before the shot's end.
  const double last = std::max(timing->in_seconds, timing->out_seconds - 1.0 / clock.fps);
  const double middle = timing->in_seconds + std::clamp(fraction, 0.0, 1.0) * (last - timing->in_seconds);
  const auto seconds = core::composition_source_seconds(*timing, middle, clock.playback_start, clock.playback_end, clock.fps,
      core::composition_elapsed_seconds(document, id, timing->in_seconds, middle, timing->speed));
  return std::floor(seconds.value_or(clock.playback_start / clock.fps) * clock.fps + 1e-9);
}

QFont card_font(const QWidget* widget) {
  auto font = widget->font();
  font.setPixelSize(12);
  return font;
}

// The shot cards. Besides moving its own cards, the list takes artboards dragged from the
// Object Manager and reports them with the shot position they were dropped at.
class ShotCards final : public QListWidget {
 public:
  using QListWidget::QListWidget;
  std::function<void(std::vector<core::Uuid>, int)> artboardsDropped;

 protected:
  void dragEnterEvent(QDragEnterEvent* event) override {
    if (!artboards(event->mimeData()).empty()) {
      event->setDropAction(Qt::CopyAction);
      event->accept();
      return;
    }
    QListWidget::dragEnterEvent(event);
  }
  void dragMoveEvent(QDragMoveEvent* event) override {
    if (!artboards(event->mimeData()).empty()) {
      event->setDropAction(Qt::CopyAction);
      event->accept();
      return;
    }
    QListWidget::dragMoveEvent(event);
  }
  void dropEvent(QDropEvent* event) override {
    auto ids = artboards(event->mimeData());
    if (ids.empty()) {
      QListWidget::dropEvent(event);
      return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    if (artboardsDropped) artboardsDropped(std::move(ids), dropRow(event->position().toPoint()));
  }

 private:
  static std::vector<core::Uuid> artboards(const QMimeData* mime) {
    std::vector<core::Uuid> ids;
    if (!mime || !mime->hasFormat(kArtboardsMime)) return ids;
    for (const auto& line : mime->data(kArtboardsMime).split('\n'))
      if (!line.isEmpty()) ids.emplace_back(line.toStdString());
    return ids;
  }
  // Dropping on a card's right half inserts after it; past the cards appends.
  int dropRow(QPoint position) const {
    const auto index = indexAt(position);
    if (!index.isValid()) return count();
    return index.row() + (position.x() > visualRect(index).center().x() ? 1 : 0);
  }
};

class CardDelegate final : public QStyledItemDelegate {
 public:
  // The hovered shot and how far across its picture the pointer is (hover scrubbing).
  using Hover = std::function<std::optional<std::pair<core::Uuid, double>>()>;
  CardDelegate(core::EditorServices& editor, DrawingThumbnails& thumbnails, std::function<double()> width,
               std::function<double()> aspect, Hover hover, QObject* parent)
      : QStyledItemDelegate(parent), editor_(editor), thumbnails_(thumbnails), width_(std::move(width)),
        aspect_(std::move(aspect)), hover_(std::move(hover)) {}

  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
    const auto layout = storyboard_card_layout({}, width_(), aspect_(), card_font(option.widget));
    return QSize(int(std::ceil(layout.card.width())) + 2 * kCardMargin,
                 int(std::ceil(layout.card.height())) + 2 * kCardMargin);
  }

  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    const auto& document = editor_.session.document();
    const core::Uuid id{index.data(kShotRole).toString().toStdString()};
    const auto* timing = shot_timing(document, id);
    if (!timing) return;
    const auto font = card_font(option.widget);
    const auto layout = storyboard_card_layout(QPointF(option.rect.topLeft()) + QPointF(kCardMargin, kCardMargin),
                                               width_(), aspect_(), font);
    const auto ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
    const auto bucket = DrawingThumbnails::bucket(layout.picture.height() * ratio);
    auto picture = thumbnails_.frame_thumbnail(timing->source, shot_frame(document, id), bucket);
    // Hover scrubbing: the frame under the pointer. Until it renders, the last frame scrubbed
    // on this same shot stays (never another shot's), so moving within a card does not flicker.
    const auto hover = hover_();
    if (hover && hover->first == id) {
      if (scrub_shot_ != id) {
        scrub_shot_ = id;
        scrub_last_ = QPixmap{};
      }
      const auto scrubbed = thumbnails_.frame_thumbnail(timing->source, shot_frame(document, id, hover->second), bucket,
                                                        std::nullopt, true);
      if (!scrubbed.isNull()) scrub_last_ = scrubbed;
      if (!scrub_last_.isNull()) picture = scrub_last_;
    } else if (scrub_shot_ == id) {
      // The pointer left this card: the next scrub starts fresh.
      scrub_shot_ = core::Uuid{};
      scrub_last_ = QPixmap{};
    }
    const auto text = storyboard_card_text(document, id, index.row() + 1, storyboard_time_display());
    paint_storyboard_card(*painter, layout, text, picture, storyboard_card_colors(option.widget), font,
                          option.state.testFlag(QStyle::State_Selected), true, ui_corner_radius(6, option.widget));
  }

 private:
  core::EditorServices& editor_;
  DrawingThumbnails& thumbnails_;
  std::function<double()> width_;
  std::function<double()> aspect_;
  Hover hover_;
  mutable core::Uuid scrub_shot_;
  mutable QPixmap scrub_last_;
};

QToolButton* header_button(QWidget* parent, const char* id, QStringView icon, const QString& accessible) {
  auto* button = new QToolButton(parent);
  button->setObjectName(QString::fromLatin1(id));
  button->setAccessibleName(accessible);
  set_icon_button(button, icon, attribute_tooltip(button->objectName()), {16, 16});
  bind_attribute_help(button, button->objectName());
  return button;
}

}  // namespace

StoryboardView::StoryboardView(core::EditorServices& editor, std::function<void()> changed,
                               std::function<void(QString)> error, QWidget* parent)
    : QWidget(parent), editor_(editor), changed_(std::move(changed)), error_(std::move(error)) {
  setObjectName(QStringLiteral("StoryboardView"));
  card_size_ = std::clamp(QSettings().value(QStringLiteral("storyboard/cardSize"), 1).toInt(), 0, 2);
  thumbnails_ = new DrawingThumbnails(editor_, this);
  auto* column = new QVBoxLayout(this);
  column->setContentsMargins(0, 0, 0, 0);
  column->setSpacing(2);
  buildHeader(column);

  auto* cards = new ShotCards(this);
  cards->artboardsDropped = [this](std::vector<core::Uuid> ids, int row) {
    const auto result = editor_.artboards.add_shots(board_, ids, std::size_t(std::max(0, row)));
    if (result.ok) select_next_ = editor_.session.selection().ordered;  // the new shots
    report(result);
  };
  cards_ = cards;
  cards_->setObjectName(QStringLiteral("StoryboardCards"));
  cards_->setAccessibleName(QStringLiteral("Storyboard shots; drag a card to reorder"));
  cards_->setToolTip(attribute_tooltip(cards_->objectName()));
  bind_attribute_help(cards_, cards_->objectName());
  cards_->setViewMode(QListView::ListMode);
  cards_->setFlow(QListView::LeftToRight);
  cards_->setWrapping(true);
  cards_->setResizeMode(QListView::Adjust);
  cards_->setUniformItemSizes(true);
  cards_->setSpacing(0);
  cards_->setDragDropMode(QAbstractItemView::InternalMove);
  cards_->setDefaultDropAction(Qt::MoveAction);
  cards_->setSelectionMode(QAbstractItemView::ExtendedSelection);
  cards_->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(cards_, &QWidget::customContextMenuRequested, this,
          [this](QPoint at) { showMenu(cards_->viewport()->mapToGlobal(at)); });
  connect(cards_->selectionModel(), &QItemSelectionModel::selectionChanged, this,
          [this] { cards_->viewport()->update(); });
  cards_->setMouseTracking(true);
  cards_->setItemDelegate(new CardDelegate(editor_, *thumbnails_, [this] { return kCardWidths[std::size_t(card_size_)]; },
                                           [this] { return pictureAspect(); },
                                           [this] { return hover_; }, cards_));
  thumbnails_->updated = [this] { cards_->viewport()->update(); };
  connect(cards_->model(), &QAbstractItemModel::rowsMoved, this, [this] { if (!refreshing_) reorder(); });
  cards_->viewport()->installEventFilter(this);
  cards_->installEventFilter(this);  // Enter, Ctrl+C and Ctrl+V
  column->addWidget(cards_, 1);
  empty_ = new QLabel(QStringLiteral("Drag artboards here from the Object Manager, or click New Shot, to lay out "
                                     "this board's shots. Playing the board plays the animatic."), this);
  empty_->setObjectName(QStringLiteral("StoryboardEmpty"));
  empty_->setWordWrap(true);
  empty_->setContentsMargins(8, 4, 8, 4);
  column->addWidget(empty_);

  // In-place editors for the title (name) and the Action, over the card line.
  name_editor_ = new QLineEdit(cards_->viewport());
  name_editor_->setObjectName(QStringLiteral("StoryboardInlineName"));
  name_editor_->setAccessibleName(QStringLiteral("Shot name"));
  name_editor_->setToolTip(attribute_tooltip(QStringLiteral("StoryboardShotName")));
  bind_attribute_help(name_editor_, QStringLiteral("StoryboardShotName"));
  name_editor_->hide();
  name_editor_->installEventFilter(this);
  action_editor_ = new QPlainTextEdit(cards_->viewport());
  action_editor_->setObjectName(QStringLiteral("StoryboardInlineAction"));
  action_editor_->setAccessibleName(QStringLiteral("Shot action"));
  action_editor_->setTabChangesFocus(true);
  action_editor_->setToolTip(attribute_tooltip(QStringLiteral("StoryboardShotAction")));
  bind_attribute_help(action_editor_, QStringLiteral("StoryboardShotAction"));
  action_editor_->hide();
  action_editor_->installEventFilter(this);

  flyout_ = new StoryboardShotFlyout(editor_, this);
  flyout_->committed = [this](const core::ActionResult& result) { report(result); };
  flyout_->neighbour = [this](const core::Uuid& shot, int step) -> std::optional<core::Uuid> {
    const auto row = rowOf(shot);
    if (!row || *row + step < 0 || *row + step >= cards_->count()) return std::nullopt;
    return shotAt(*row + step);
  };
  // Tab moved the flyout on to another shot: that shot becomes the selected card.
  flyout_->shotChanged = [this](const core::Uuid& shot) {
    const auto row = rowOf(shot);
    if (!row) return;
    const QSignalBlocker block(cards_->selectionModel());
    cards_->clearSelection();
    cards_->item(*row)->setSelected(true);
    cards_->setCurrentRow(*row, QItemSelectionModel::NoUpdate);
    cards_->scrollToItem(cards_->item(*row));
    cards_->viewport()->update();
  };
}

StoryboardView::~StoryboardView() = default;

void StoryboardView::buildHeader(QVBoxLayout* column) {
  auto* header = new QHBoxLayout;
  header->setContentsMargins(8, 4, 6, 0);
  header->setSpacing(6);
  board_label_ = new QLabel(this);
  board_label_->setObjectName(QStringLiteral("StoryboardBoard"));
  auto bold = board_label_->font();
  bold.setBold(true);
  board_label_->setFont(bold);
  header->addWidget(board_label_);
  summary_ = new QLabel(this);
  summary_->setObjectName(QStringLiteral("StoryboardSummary"));
  summary_->setEnabled(false);  // the theme's dimmed text
  header->addWidget(summary_, 1);

  auto* new_shot = new QPushButton(QStringLiteral("New Shot"), this);
  new_shot->setObjectName(QStringLiteral("StoryboardNewShot"));
  set_icon_button(new_shot, u"plus", attribute_tooltip(new_shot->objectName()), {16, 16});
  new_shot->setText(QStringLiteral("New Shot"));
  bind_attribute_help(new_shot, new_shot->objectName());
  connect(new_shot, &QPushButton::clicked, this, [this] { addNewShot(); });
  header->addWidget(new_shot);

  // Card size presets.
  auto* sizes = new QButtonGroup(this);
  sizes->setExclusive(true);
  const std::array<QString, 3> names{QStringLiteral("S"), QStringLiteral("M"), QStringLiteral("L")};
  const std::array<QString, 3> accessible{QStringLiteral("Small cards"), QStringLiteral("Medium cards"),
                                          QStringLiteral("Large cards")};
  for (int size = 0; size < 3; ++size) {
    auto* button = new QToolButton(this);
    button->setObjectName(QStringLiteral("StoryboardCardSize%1").arg(names[std::size_t(size)]));
    button->setText(names[std::size_t(size)]);
    button->setAccessibleName(accessible[std::size_t(size)]);
    button->setCheckable(true);
    button->setChecked(size == card_size_);
    button->setToolTip(attribute_tooltip(QStringLiteral("StoryboardCardSize")));
    bind_attribute_help(button, QStringLiteral("StoryboardCardSize"));
    sizes->addButton(button, size);
    header->addWidget(button);
  }
  connect(sizes, &QButtonGroup::idClicked, this, [this](int size) { setCardSize(size); });

  auto* edit = header_button(this, "StoryboardEditShots", u"sliders-horizontal", QStringLiteral("Edit selected shots"));
  connect(edit, &QToolButton::clicked, this,
          [this, edit] { editSelected(edit->mapToGlobal(QPoint(0, edit->height()))); });
  header->addWidget(edit);

  // Voice-over: each shot's Dialogue spoken by its Voice, fitted to the shot's length.
  voice_button_ = header_button(this, "StoryboardGenerateVoice", u"message-circle", QStringLiteral("Generate voice-over"));
  connect(voice_button_, &QToolButton::clicked, this, [this] { generateVoices(); });
  header->addWidget(voice_button_);

  // The board as an interactive web page: shot videos or stills with an index.html.
  auto* html = header_button(this, "StoryboardHtmlExport", u"globe", QStringLiteral("Export storyboard as HTML"));
  connect(html, &QToolButton::clicked, this, [this] {
    if (board_.empty()) return;
    (void)storyboard_html_dialog(editor_, board_, this, error_);
  });
  header->addWidget(html);

  auto* print = header_button(this, "StoryboardPrintButton", u"printer", QStringLiteral("Print storyboard"));
  connect(print, &QToolButton::clicked, this, [this] {
    if (board_.empty()) return;
    print_storyboard_dialog(editor_, board_, this, error_);
  });
  header->addWidget(print);

  auto* settings = header_button(this, "StoryboardSettings", u"settings", QStringLiteral("Storyboard settings"));
  buildSettings(settings);
  header->addWidget(settings);
  column->addLayout(header);
}

void StoryboardView::buildSettings(QToolButton* button) {
  auto* menu = new QMenu(this);
  menu->setObjectName(QStringLiteral("StoryboardSettingsMenu"));
  auto* panel = new QWidget(menu);
  panel->setObjectName(QStringLiteral("StoryboardSettingsPanel"));
  auto* layout = new QVBoxLayout(panel);
  layout->setContentsMargins(10, 8, 10, 10);
  layout->setSpacing(6);
  const auto display = storyboard_time_display();

  auto* time_row = new QHBoxLayout;
  time_row->setSpacing(4);
  time_row->addWidget(new QLabel(QStringLiteral("Time"), panel));
  auto* formats = new QButtonGroup(panel);
  formats->setExclusive(true);
  const std::array<QString, 3> labels{QStringLiteral("Frames"), QStringLiteral("Seconds"), QStringLiteral("Timecode")};
  for (int format = 0; format < 3; ++format) {
    auto* option = new QPushButton(labels[std::size_t(format)], panel);
    option->setObjectName(QStringLiteral("StoryboardTimeFormat%1").arg(labels[std::size_t(format)]));
    option->setCheckable(true);
    option->setChecked(int(display.format) == format);
    option->setToolTip(attribute_tooltip(QStringLiteral("StoryboardTimeFormat")));
    bind_attribute_help(option, QStringLiteral("StoryboardTimeFormat"));
    formats->addButton(option, format);
    time_row->addWidget(option);
  }
  layout->addLayout(time_row);

  auto* show_row = new QHBoxLayout;
  show_row->addWidget(new QLabel(QStringLiteral("Show"), panel));
  auto* range = new QCheckBox(QStringLiteral("Start / End"), panel);
  range->setObjectName(QStringLiteral("StoryboardShowRange"));
  range->setChecked(display.show_range);
  range->setToolTip(attribute_tooltip(range->objectName()));
  bind_attribute_help(range, range->objectName());
  auto* length = new QCheckBox(QStringLiteral("Length"), panel);
  length->setObjectName(QStringLiteral("StoryboardShowLength"));
  length->setChecked(display.show_length);
  length->setToolTip(attribute_tooltip(length->objectName()));
  bind_attribute_help(length, length->objectName());
  show_row->addWidget(range);
  show_row->addWidget(length);
  show_row->addStretch(1);
  layout->addLayout(show_row);

  // Voices: the downloadable voice model Generate Voice uses, and the manager that installs it.
  auto* voice_row = new QHBoxLayout;
  voice_row->addWidget(new QLabel(QStringLiteral("Voices"), panel));
  auto* voice_state = new QLabel(panel);
  voice_state->setObjectName(QStringLiteral("StoryboardVoiceModelState"));
  voice_state->setEnabled(false);  // the theme's dimmed text
  voice_row->addWidget(voice_state, 1);
  auto* manage = new QPushButton(QStringLiteral("Manage Voices…"), panel);
  manage->setObjectName(QStringLiteral("StoryboardVoiceModels"));
  manage->setToolTip(attribute_tooltip(manage->objectName()));
  bind_attribute_help(manage, manage->objectName());
  voice_row->addWidget(manage);
  layout->addLayout(voice_row);
  const auto show_voice_state = [voice_state] {
    voice_state->setText(installed_voice_model() ? QStringLiteral("Installed") : QStringLiteral("Not installed"));
  };
  show_voice_state();
  connect(menu, &QMenu::aboutToShow, this, show_voice_state);
  connect(manage, &QPushButton::clicked, this, [this, menu] {
    menu->hide();
    show_depth_ai_models_dialog(this, QString::fromLatin1(kVoiceModelId));
  });

  const auto apply = [this, formats, range, length] {
    StoryboardTimeDisplay next;
    next.format = static_cast<StoryboardTimeFormat>(std::max(0, formats->checkedId()));
    next.show_range = range->isChecked();
    next.show_length = length->isChecked();
    set_storyboard_time_display(next);
    refresh();
  };
  connect(formats, &QButtonGroup::idClicked, this, apply);
  connect(range, &QCheckBox::toggled, this, apply);
  connect(length, &QCheckBox::toggled, this, apply);

  auto* action = new QWidgetAction(menu);
  action->setDefaultWidget(panel);
  menu->addAction(action);
  button->setPopupMode(QToolButton::InstantPopup);
  button->setProperty("lucideMenuButton", true);  // No menu chevron over the icon.
  button->setMenu(menu);
}

void StoryboardView::setCardSize(int size) {
  card_size_ = std::clamp(size, 0, 2);
  QSettings().setValue(QStringLiteral("storyboard/cardSize"), card_size_);
  layoutCards();
}

void StoryboardView::layoutCards() {
  finishInlineEdit(true);
  cards_->doItemsLayout();
  cards_->viewport()->update();
}

double StoryboardView::pictureAspect() const {
  const auto& document = editor_.session.document();
  const auto* board = board_.empty() ? nullptr : document.find_artboard(board_);
  return board && board->height > 0 ? board->width / board->height : 16.0 / 9.0;
}

core::Uuid StoryboardView::shotAt(int row) const {
  const auto* item = cards_->item(row);
  return item ? core::Uuid{item->data(kShotRole).toString().toStdString()} : core::Uuid{};
}

std::optional<int> StoryboardView::rowOf(const core::Uuid& shot) const {
  for (int row = 0; row < cards_->count(); ++row)
    if (shotAt(row) == shot) return row;
  return std::nullopt;
}

QRect StoryboardView::cardRect(int row) const {
  return cards_->visualRect(cards_->model()->index(row, 0));
}

void StoryboardView::report(const core::ActionResult& result) {
  if (!result.ok && error_) error_(QString::fromStdString(result.message));
  if (changed_) changed_();
}

void StoryboardView::reorder() {
  std::vector<core::Uuid> order;
  for (int row = 0; row < cards_->count(); ++row) order.push_back(shotAt(row));
  report(editor_.artboards.reorder_shots(board_, order));
}

void StoryboardView::openShot(const core::Uuid& shot) {
  const auto* timing = shot_timing(editor_.session.document(), shot);
  if (!timing) return;
  const auto source = timing->source;
  if (revealArtboard) {
    revealArtboard(source);
    if (changed_) changed_();
    return;
  }
  const auto result = editor_.artboards.open_artboard(shot);
  if (result.ok && frameArtboard) frameArtboard(source);
  report(result);
}

void StoryboardView::addNewShot() {
  const auto selected = selectedShots();
  const auto row = selected.empty() ? std::nullopt : rowOf(selected.back());
  const auto index = row ? std::size_t(*row + 1) : std::size_t(cards_->count());
  const auto result = editor_.artboards.new_shot(board_, index);
  // The new shot is selected and opens for drawing; the storyboard stays on its board.
  const auto placement = editor_.session.selection().primary;
  if (result.ok && placement) select_next_ = {*placement};
  if (result.ok && placement) openShot(*placement);
  else report(result);
}

void StoryboardView::click(int row, StoryboardCardPart part, QPoint global) {
  const auto shot = shotAt(row);
  if (shot.empty()) return;
  switch (part) {
    case StoryboardCardPart::picture: openShot(shot); return;
    case StoryboardCardPart::title: editName(row); return;
    case StoryboardCardPart::action: editAction(row); return;
    case StoryboardCardPart::timing: flyout_->open({shot}, StoryboardFlyoutSection::timing, global); return;
    case StoryboardCardPart::camera: flyout_->open({shot}, StoryboardFlyoutSection::camera, global); return;
    case StoryboardCardPart::dialogue: flyout_->open({shot}, StoryboardFlyoutSection::dialogue, global); return;
    case StoryboardCardPart::none: return;
  }
}

std::vector<core::Uuid> StoryboardView::selectedShots() const {
  std::vector<core::Uuid> shots;
  for (int row = 0; row < cards_->count(); ++row)
    if (cards_->item(row)->isSelected()) shots.push_back(shotAt(row));
  return shots;
}

void StoryboardView::generateVoices() {
  if (board_.empty()) return;
  if (!voice_job_) {
    voice_job_ = new StoryboardVoiceJob(editor_, this);
    voice_job_->progress = [this](const QString& text) {
      voice_progress_ = text;
      voice_button_->setEnabled(text.isEmpty());
      refresh();
    };
    voice_job_->finished = [this](const core::ActionResult& result, const QStringList& notes) {
      voice_button_->setEnabled(true);
      if (changed_ && result.ok) changed_();
      refresh();
      QStringList messages;
      if (!result.ok && !result.message.empty()) messages.push_back(QString::fromStdString(result.message));
      messages += notes;
      if (!messages.isEmpty() && error_) error_(messages.join(u' '));
    };
  }
  if (voice_job_->running()) return;
  auto shots = selectedShots();
  if (shots.empty()) shots = editor_.artboards.storyboard_shots(board_);
  (void)voice_job_->start(board_, shots, this);
}

void StoryboardView::editSelected(QPoint global) {
  const auto shots = selectedShots();
  if (shots.empty()) return;
  flyout_->open(shots, StoryboardFlyoutSection::camera, global);
}

void StoryboardView::showMenu(QPoint global) {
  // A right click on an unselected card selected it; on a selected card the selection stays.
  const auto shots = selectedShots();
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("StoryboardShotMenu"));
  auto* edit = menu.addAction(shots.size() > 1 ? QStringLiteral("Edit %1 Shots").arg(shots.size())
                                               : QStringLiteral("Edit Shot"));
  edit->setObjectName(QStringLiteral("StoryboardMenuEdit"));
  edit->setEnabled(!shots.empty());
  connect(edit, &QAction::triggered, this, [this, global] { editSelected(global); });
  menu.addSeparator();
  auto* copy = menu.addAction(QStringLiteral("Copy Shot Settings"));
  copy->setObjectName(QStringLiteral("StoryboardMenuCopy"));
  copy->setShortcut(QKeySequence::Copy);
  copy->setEnabled(shots.size() == 1);
  connect(copy, &QAction::triggered, this, [this] { copySettings(); });
  auto* paste = menu.addAction(shots.size() > 1 ? QStringLiteral("Paste Shot Settings to %1 Shots").arg(shots.size())
                                                : QStringLiteral("Paste Shot Settings"));
  paste->setObjectName(QStringLiteral("StoryboardMenuPaste"));
  paste->setShortcut(QKeySequence::Paste);
  const auto* mime = QGuiApplication::clipboard()->mimeData();
  paste->setEnabled(!shots.empty() && mime && mime->hasFormat(kShotSettingsMime));
  connect(paste, &QAction::triggered, this, [this] { pasteSettings(); });
  for (auto* action : menu.actions()) {
    if (action->isSeparator()) continue;
    action->setToolTip(attribute_tooltip(action->objectName()));
  }
  menu.setToolTipsVisible(true);
  menu.exec(global);
}

// Copies the camera choices (not the name, timing, Action or Dialogue) of the selected shot.
void StoryboardView::copySettings() {
  const auto shots = selectedShots();
  if (shots.size() != 1) return;
  const auto* timing = shot_timing(editor_.session.document(), shots.front());
  if (!timing) return;
  QJsonObject settings;
  for (std::size_t group = 0; group < core::kShotDetailCount; ++group)
    if (const auto* choice = core::shot_choice(timing->details, core::ShotDetail(group)))
      settings.insert(QString::fromUtf8(core::kShotDetailGroups[group].token.data(),
                                        qsizetype(core::kShotDetailGroups[group].token.size())),
                      QString::fromUtf8(choice->token.data(), qsizetype(choice->token.size())));
  auto* mime = new QMimeData;
  mime->setData(kShotSettingsMime, QJsonDocument(settings).toJson(QJsonDocument::Compact));
  mime->setText(QString::fromStdString(core::shot_camera_line(timing->details)));
  QGuiApplication::clipboard()->setMimeData(mime);
}

// Gives every selected shot the copied camera choices, as one undo step.
void StoryboardView::pasteSettings() {
  const auto* mime = QGuiApplication::clipboard()->mimeData();
  if (!mime || !mime->hasFormat(kShotSettingsMime)) return;
  const auto settings = QJsonDocument::fromJson(mime->data(kShotSettingsMime)).object();
  core::ShotDetails details{};
  for (std::size_t group = 0; group < core::kShotDetailCount; ++group) {
    const auto token = QString::fromUtf8(core::kShotDetailGroups[group].token.data(),
                                         qsizetype(core::kShotDetailGroups[group].token.size()));
    if (!settings.contains(token)) continue;
    const auto value = core::shot_choice_value(core::ShotDetail(group), settings.value(token).toString().toStdString());
    if (value) details[group] = *value;
  }
  std::vector<std::pair<core::Uuid, core::ShotEdit>> edits;
  for (const auto& shot : selectedShots()) {
    core::ShotEdit edit;
    edit.details = details;
    edits.emplace_back(shot, std::move(edit));
  }
  if (!edits.empty()) report(editor_.artboards.edit_shots(edits));
}

void StoryboardView::editName(int row) {
  finishInlineEdit(true);
  inline_shot_ = shotAt(row);
  const auto layout = storyboard_card_layout(QPointF(cardRect(row).topLeft()) + QPointF(kCardMargin, kCardMargin),
                                             kCardWidths[std::size_t(card_size_)], pictureAspect(), card_font(this));
  name_editor_->setGeometry(layout.title.adjusted(-3, -2, 3, 2).toRect());
  name_editor_->setText(QString::fromStdString(std::string(editor_.session.document().name_of(inline_shot_))));
  name_editor_->show();
  name_editor_->setFocus(Qt::MouseFocusReason);
  name_editor_->selectAll();
}

void StoryboardView::editAction(int row) {
  finishInlineEdit(true);
  inline_shot_ = shotAt(row);
  const auto* timing = shot_timing(editor_.session.document(), inline_shot_);
  if (!timing) return;
  const auto layout = storyboard_card_layout(QPointF(cardRect(row).topLeft()) + QPointF(kCardMargin, kCardMargin),
                                             kCardWidths[std::size_t(card_size_)], pictureAspect(), card_font(this));
  // The Action and Dialogue lines together, so there is room to write.
  action_editor_->setGeometry(layout.action.united(layout.dialogue).adjusted(-3, -2, 3, 2).toRect());
  action_editor_->setPlainText(QString::fromStdString(timing->action));
  action_editor_->show();
  action_editor_->setFocus(Qt::MouseFocusReason);
  action_editor_->selectAll();
}

void StoryboardView::finishInlineEdit(bool commit) {
  const auto shot = std::exchange(inline_shot_, core::Uuid{});
  if (shot.empty()) return;
  core::ShotEdit edit;
  if (name_editor_->isVisible()) {
    const auto name = name_editor_->text().trimmed().toStdString();
    if (commit && !name.empty() && name != editor_.session.document().name_of(shot)) edit.name = name;
    name_editor_->hide();
  }
  if (action_editor_->isVisible()) {
    const auto* timing = shot_timing(editor_.session.document(), shot);
    const auto action = action_editor_->toPlainText().toStdString();
    if (commit && timing && action != timing->action) edit.action = action;
    action_editor_->hide();
  }
  if (edit.name || edit.action) report(editor_.artboards.edit_shot(shot, edit));
  cards_->setFocus(Qt::OtherFocusReason);
}

bool StoryboardView::eventFilter(QObject* watched, QEvent* event) {
  // In-place editors: Enter (Ctrl+Enter in the Action) or leaving commits, Escape discards.
  if (watched == name_editor_ || watched == action_editor_) {
    if (event->type() == QEvent::FocusOut && !inline_shot_.empty()) finishInlineEdit(true);
    if (event->type() == QEvent::KeyPress) {
      const auto* key = static_cast<QKeyEvent*>(event);
      const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
      if (key->key() == Qt::Key_Escape) {
        finishInlineEdit(false);
        return true;
      }
      if (enter && (watched == name_editor_ || key->modifiers().testFlag(Qt::ControlModifier))) {
        finishInlineEdit(true);
        return true;
      }
    }
    return QWidget::eventFilter(watched, event);
  }
  // The card list's keys: Enter edits the selected shots; Ctrl+C and Ctrl+V copy and paste
  // their camera settings (taken before the application's own Copy and Paste).
  if (watched == cards_) {
    const auto shortcut = [](const QKeyEvent* key) {
      if (key->matches(QKeySequence::Copy)) return 1;
      if (key->matches(QKeySequence::Paste)) return 2;
      if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) return 3;
      return 0;
    };
    if (event->type() == QEvent::ShortcutOverride && shortcut(static_cast<QKeyEvent*>(event)) != 0) {
      event->accept();
      return true;
    }
    if (event->type() == QEvent::KeyPress) {
      switch (shortcut(static_cast<QKeyEvent*>(event))) {
        case 1: copySettings(); return true;
        case 2: pasteSettings(); return true;
        case 3: {
          const auto shots = selectedShots();
          const auto row = shots.empty() ? std::nullopt : rowOf(shots.front());
          if (row) editSelected(cards_->viewport()->mapToGlobal(cardRect(*row).center()));
          return true;
        }
        default: break;
      }
    }
    return QWidget::eventFilter(watched, event);
  }
  if (watched != cards_->viewport()) return QWidget::eventFilter(watched, event);
  // A double-click never starts a card drag. Its first click already acted (and may have
  // opened the shot and moved the cards), and the list would measure the drag from that
  // first press: the second press held a pixel too long started a system drag (Windows
  // DoDragDrop), which crashed. From the double-click until the button is released, button
  // moves are not passed to the list.
  if (event->type() == QEvent::MouseButtonDblClick) {
    double_click_held_ = true;
    return true;
  }
  if (double_click_held_) {
    if (event->type() == QEvent::MouseButtonRelease) {
      double_click_held_ = false;
      return true;
    }
    if (event->type() == QEvent::MouseMove && static_cast<QMouseEvent*>(event)->buttons() != Qt::NoButton) return true;
    if (event->type() == QEvent::MouseMove) double_click_held_ = false;
  }
  // Hover scrubbing: across a card's picture, left to right is the shot's first to last frame.
  if (event->type() == QEvent::MouseMove || event->type() == QEvent::Leave) {
    std::optional<std::pair<core::Uuid, double>> hover;
    if (event->type() == QEvent::MouseMove) {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      const auto point = mouse->position();
      const auto index = mouse->buttons() == Qt::NoButton ? cards_->indexAt(point.toPoint()) : QModelIndex{};
      if (index.isValid()) {
        const auto layout = storyboard_card_layout(
            QPointF(cards_->visualRect(index).topLeft()) + QPointF(kCardMargin, kCardMargin),
            kCardWidths[std::size_t(card_size_)], pictureAspect(), card_font(this));
        if (layout.picture.contains(point))
          hover = std::pair{shotAt(index.row()), (point.x() - layout.picture.left()) / layout.picture.width()};
      }
    }
    if (hover != hover_) {
      // Repaint the card left and the card entered; nothing else changes.
      for (const auto& shot : {hover_ ? hover_->first : core::Uuid{}, hover ? hover->first : core::Uuid{}})
        if (const auto row = shot.empty() ? std::nullopt : rowOf(shot)) cards_->viewport()->update(cardRect(*row));
      hover_ = hover;
      // No hover help over a picture: it would cover the frames being scrubbed.
      cards_->setProperty(attribute_help_paused_key, hover.has_value());
      if (hover) QToolTip::hideText();
    }
  }
  if (event->type() == QEvent::MouseButtonPress) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    press_ = mouse->position().toPoint();
    press_modifiers_ = mouse->modifiers();
  } else if (event->type() == QEvent::MouseButtonRelease) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    const auto point = mouse->position().toPoint();
    // Ctrl and Shift clicks only change the selection; a press that became a drag is no click.
    const bool selecting = press_modifiers_.testAnyFlags(Qt::ControlModifier | Qt::ShiftModifier);
    if (mouse->button() == Qt::LeftButton && !selecting &&
        (point - press_).manhattanLength() < QApplication::startDragDistance()) {
      const auto index = cards_->indexAt(point);
      if (index.isValid()) {
        const auto layout = storyboard_card_layout(
            QPointF(cards_->visualRect(index).topLeft()) + QPointF(kCardMargin, kCardMargin),
            kCardWidths[std::size_t(card_size_)], pictureAspect(), card_font(this));
        const auto part = storyboard_card_part(layout, QPointF(point));
        const int row = index.row();
        const auto global = mouse->globalPosition().toPoint();
        // After the list finishes its own release (selection), so the click sees it.
        QMetaObject::invokeMethod(this, [this, row, part, global] { click(row, part, global); }, Qt::QueuedConnection);
      }
    }
  }
  return QWidget::eventFilter(watched, event);
}

void StoryboardView::refresh() {
  if (!inline_shot_.empty() || flyout_->isOpen()) {
    cards_->viewport()->update();
    return;
  }
  refreshing_ = true;
  const auto& document = editor_.session.document();
  const auto active = editor_.session.active_artboard_id();
  // Opening a shot to draw in it keeps the storyboard on the board that places it.
  const auto source_of = [&](const core::Uuid& shot) {
    const auto* timing = shot_timing(document, shot);
    return timing ? timing->source : core::Uuid{};
  };
  const auto board_shots = board_.empty() || !document.find_artboard(board_)
      ? std::vector<core::Uuid>{} : editor_.artboards.storyboard_shots(board_);
  if (std::ranges::none_of(board_shots, [&](const core::Uuid& shot) { return source_of(shot) == active; }))
    board_ = active;
  const auto shots = editor_.artboards.storyboard_shots(board_);
  const auto* board = document.find_artboard(board_);
  board_label_->setText(board ? QString::fromStdString(board->name) : QString{});

  // The shot count and total time, in the cards' time format.
  const auto display = storyboard_time_display();
  double total = 0;
  for (const auto& shot : shots)
    if (const auto* timing = shot_timing(document, shot)) total += std::max(0.0, timing->out_seconds - timing->in_seconds);
  const double fps = board ? document.timeline(board_).fps : document.timeline().fps;
  auto total_text = storyboard_time_text(total, fps, display.format);
  if (display.format == StoryboardTimeFormat::frames) total_text += QStringLiteral(" f");
  if (display.format == StoryboardTimeFormat::seconds) total_text += QStringLiteral(" s");
  summary_->setText(!voice_progress_.isEmpty() ? voice_progress_
                    : shots.empty()            ? QString{}
                                               : QStringLiteral("%1 shot%2 · %3").arg(shots.size())
                                                     .arg(shots.size() == 1 ? QString{} : QStringLiteral("s")).arg(total_text));

  const QSignalBlocker block(cards_);
  // Rebuilding the cards would end a card drag that has just started.
  bool same = cards_->count() == int(shots.size());
  for (int row = 0; same && row < cards_->count(); ++row) same = shotAt(row) == shots[std::size_t(row)];
  const auto selected = selectedShots();
  if (!same) {
    cards_->clear();
    for (const auto& shot : shots) {
      auto* item = new QListWidgetItem(cards_);
      item->setData(kShotRole, QString::fromStdString(shot.text()));
      item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
      item->setToolTip(cards_->toolTip());
    }
  }
  // Just added shots are selected; otherwise rebuilt cards keep their selection, and with
  // none the open shot is selected.
  const auto keep = select_next_.empty() ? selected : std::exchange(select_next_, {});
  if (!same || keep != selected)
    for (int row = 0; row < cards_->count(); ++row) {
      const bool chosen = std::ranges::find(keep, shotAt(row)) != keep.end();
      cards_->item(row)->setSelected(chosen);
      if (chosen && keep != selected) cards_->scrollToItem(cards_->item(row));
    }
  if (selectedShots().empty())
    for (int row = 0; row < cards_->count(); ++row)
      if (active != board_ && source_of(shotAt(row)) == active) cards_->item(row)->setSelected(true);
  empty_->setVisible(shots.empty());
  cards_->doItemsLayout();
  cards_->viewport()->update();
  refreshing_ = false;
}

}  // namespace vecto::ui::windows
