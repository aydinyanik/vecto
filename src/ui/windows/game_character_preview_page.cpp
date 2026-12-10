#include "game_character_preview_page.hpp"

#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "game_character_preview_canvas.hpp"
#include "lottie_rasterizer.hpp"
#include "mixed_value_widgets.hpp"
#include "../numeric_field_factory.hpp"
#include "ui_canvas_theme.hpp"
#include "ui_icons.hpp"
#include "ui_theme_colors.hpp"
#include "../../renderer/skia_game_character_preview.hpp"
#include "vecto/core/character_definition.hpp"  // PREVIEW-POLISH: the Skins
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/game_character_intent.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QFontMetricsF>
#include <QtGui/QImage>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace vecto::ui::windows {
namespace {

using application::GameCharacterPreviewMode;

// The interface's roles, from the shared palette (canonical Dark values mapped to the theme).
QColor accent_color(const QWidget* widget) { return theme_color(QColor(QStringLiteral("#DFAD78")), widget); }
QColor bright_color(const QWidget* widget) { return theme_color(QColor::fromRgbF(.94F, .94F, .94F), widget); }
QColor secondary_color(const QWidget* widget) { return theme_color(QColor::fromRgbF(.60F, .60F, .60F), widget); }
QColor strong_border_color(const QWidget* widget) { return theme_color(QColor::fromRgbF(.28F, .28F, .28F), widget); }
core::Color core_color(const QColor& color) { return {color.redF(), color.greenF(), color.blueF(), color.alphaF()}; }

// Drift in the mock-up's form: two decimals, two significant digits below a hundredth.
QString drift_text(double value) {
  return value >= 0.01 || value == 0 ? QString::number(value, 'f', 2) : QString::number(value, 'g', 2);
}

// Plain text in an interface colour, rendered once with Qt, for the view (no box behind it).
std::shared_ptr<const renderer::OverlayLabelImage> text_image(const QString& text, const QColor& color,
                                                             double device_scale) {
  QFont font = QApplication::font();
  font.setPixelSize(12);
  const QFontMetricsF metrics(font);
  const QSizeF size(std::ceil(metrics.horizontalAdvance(text)) + 2, std::ceil(metrics.height()) + 2);
  QImage image(int(std::ceil(size.width() * device_scale)), int(std::ceil(size.height() * device_scale)),
               QImage::Format_ARGB32_Premultiplied);
  image.setDevicePixelRatio(device_scale);
  image.fill(Qt::transparent);
  {
    QPainter painter(&image);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setFont(font);
    painter.setPen(color);
    painter.drawText(QRectF(QPointF(), size), Qt::AlignLeft | Qt::AlignVCenter, text);
  }
  std::vector<std::uint8_t> bgra(std::size_t(image.width()) * std::size_t(image.height()) * 4);
  for (int y = 0; y < image.height(); ++y)
    std::memcpy(bgra.data() + std::size_t(y) * std::size_t(image.width()) * 4, image.constScanLine(y),
                std::size_t(image.width()) * 4);
  return std::make_shared<const renderer::OverlayLabelImage>(image.width(), image.height(), std::move(bgra));
}

// The view's frame when it holds no picture: the workspace colour inside the view's border.
class EmptyView final : public QWidget {
 public:
  using QWidget::QWidget;

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto workspace = canvas_theme_palette().workspace[0];
    painter.setBrush(QColor::fromRgbF(float(workspace.red), float(workspace.green), float(workspace.blue)));
    painter.setPen(QPen(strong_border_color(this), 1));
    const qreal radius = ui_corner_radius(6, this);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
  }
};

// The legend's heat scale: Accent from clear to full, as the heat grows towards the Tolerance.
class DriftRamp final : public QWidget {
 public:
  explicit DriftRamp(QWidget* parent) : QWidget(parent) { setFixedSize(90, 8); }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    auto clear = accent_color(this);
    clear.setAlphaF(0);
    QLinearGradient ramp(0, 0, width(), 0);
    ramp.setColorAt(0, clear);
    ramp.setColorAt(1, accent_color(this));
    painter.setBrush(ramp);
    painter.setPen(QPen(strong_border_color(this), 1));
    const qreal radius = ui_corner_radius(4, this);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
  }
};

// The legend's mark of a point beyond the Tolerance: a solid Accent dot with a bright ring.
class DriftDot final : public QWidget {
 public:
  explicit DriftDot(QWidget* parent) : QWidget(parent) { setFixedSize(12, 12); }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(accent_color(this));
    painter.setPen(QPen(bright_color(this), 1.5));
    painter.drawEllipse(QRectF(1.25, 1.25, 9.5, 9.5));
  }
};

QLabel* caption(const QString& text, QWidget* parent) {
  auto* label = new QLabel(text, parent);
  label->setObjectName(QStringLiteral("gameCharacterPreviewCaption"));
  return label;
}

}  // namespace

GameCharacterPreviewPage::GameCharacterPreviewPage(core::EditorServices& editor, QWidget* parent)
    : QWidget(parent), editor_(editor) {
  setObjectName(QStringLiteral("gameCharacterPreviewPage"));
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 12, 0, 0);
  layout->setSpacing(12);

  // Action.
  auto* top = new QHBoxLayout;
  top->setSpacing(10);
  top->addWidget(caption(QStringLiteral("Action"), this));
  action_ = new QComboBox(this);
  action_->setObjectName(QStringLiteral("game_character.preview.action"));
  action_->setAccessibleName(QStringLiteral("Action"));
  action_->setFixedWidth(180);
  bind_attribute_help(action_, QStringLiteral("game_character.preview.action"));
  top->addWidget(action_);
  // GAME-042: Blend To (None or another Action) and the crossfade's Mix time.
  top->addSpacing(10);
  top->addWidget(caption(QStringLiteral("Blend To"), this));
  blend_to_ = new QComboBox(this);
  blend_to_->setObjectName(QStringLiteral("game_character.preview.blend_to"));
  blend_to_->setAccessibleName(QStringLiteral("Blend To"));
  blend_to_->setFixedWidth(160);
  bind_attribute_help(blend_to_, QStringLiteral("game_character.preview.blend_to"));
  top->addWidget(blend_to_);
  auto* mix = ui::make_numeric_field(QStringLiteral("Mix"), 0.2,
                                     {.object_name = QStringLiteral("game_character.preview.mix"),
                                      .accessible_name = QStringLiteral("Mix"), .minimum = 0, .maximum = 2,
                                      .decimals = 2, .step = 0.05, .suffix = QStringLiteral(" s")},
                                     this);
  mix->setFixedWidth(120);
  mix_field_ = mix;
  mix_ = mix->editor();
  mix_->setValue(0.2);  // the default is only the reset value; start at 0.2 s
  bind_attribute_help(mix, QStringLiteral("game_character.preview.mix"));
  bind_attribute_help(mix_, QStringLiteral("game_character.preview.mix"));
  top->addWidget(mix);
  // PREVIEW-POLISH: the Skin the preview shows (None or one of the character's Skins), only for a
  // character with Skins. Preview only: the document's Active Skin stays.
  skin_field_ = new QWidget(this);
  auto* skin = new QHBoxLayout(skin_field_);
  skin->setContentsMargins(10, 0, 0, 0);
  skin->setSpacing(10);
  skin->addWidget(caption(QStringLiteral("Skin"), skin_field_));
  skin_ = new QComboBox(skin_field_);
  skin_->setObjectName(QStringLiteral("game_character.preview.skin"));
  skin_->setAccessibleName(QStringLiteral("Skin"));
  skin_->setFixedWidth(140);
  bind_attribute_help(skin_, QStringLiteral("game_character.preview.skin"));
  skin->addWidget(skin_);
  skin_field_->setVisible(false);
  top->addWidget(skin_field_);
  top->addStretch(1);
  layout->addLayout(top);

  // The view, or its empty state (Fit Corrections, fitting, preparing).
  stack_ = new QStackedWidget(this);
  canvas_ = new GameCharacterPreviewCanvas(stack_);
  bind_attribute_help(canvas_, QStringLiteral("game_character.preview.view"));
  stack_->addWidget(canvas_);
  auto* empty = new EmptyView(stack_);
  empty->setObjectName(QStringLiteral("gameCharacterPreviewEmpty"));
  auto* empty_layout = new QVBoxLayout(empty);
  empty_layout->setSpacing(12);
  empty_layout->addStretch(1);
  empty_text_ = new QLabel(empty);
  empty_text_->setObjectName(QStringLiteral("game_character.preview.state"));
  empty_text_->setAlignment(Qt::AlignCenter);
  empty_text_->setWordWrap(true);
  bind_attribute_help(empty_text_, QStringLiteral("game_character.preview.state"));
  empty_layout->addWidget(empty_text_);
  fit_ = new QPushButton(QStringLiteral("Fit Corrections"), empty);
  fit_->setObjectName(QStringLiteral("game_character.preview.fit"));
  bind_attribute_help(fit_, QStringLiteral("game_character.preview.fit"));
  empty_layout->addWidget(fit_, 0, Qt::AlignHCenter);
  empty_layout->addStretch(1);
  stack_->addWidget(empty);
  layout->addWidget(stack_, 1);

  // Play, Frame, Mode, Drift, Show.
  bar_ = new QWidget(this);
  bar_->setObjectName(QStringLiteral("gameCharacterPreviewBar"));
  auto* bar = new QHBoxLayout(bar_);
  bar->setContentsMargins(0, 0, 0, 0);
  bar->setSpacing(10);
  play_ = new QToolButton(bar_);
  play_->setObjectName(QStringLiteral("game_character.preview.play"));
  set_icon_button(play_, u"play", QString(), {16, 16});
  play_->setFixedSize(28, 28);
  bind_attribute_help(play_, QStringLiteral("game_character.preview.play"));
  bar->addWidget(play_);
  auto* frame = ui::make_numeric_field(QStringLiteral("Frame"), 0,
                                       {.object_name = QStringLiteral("game_character.preview.frame"),
                                        .accessible_name = QStringLiteral("Frame"), .minimum = 0, .maximum = 0,
                                        .decimals = 0, .step = 1, .suffix = QStringLiteral(" f")},
                                       bar_);
  frame->setFixedWidth(130);
  frame_ = frame->editor();
  bind_attribute_help(frame, QStringLiteral("game_character.preview.frame"));
  bind_attribute_help(frame_, QStringLiteral("game_character.preview.frame"));
  bar->addWidget(frame);
  bar->addSpacing(10);
  auto* mode_label = caption(QStringLiteral("Mode"), bar_);
  bar->addWidget(mode_label);
  mode_ = new QComboBox(bar_);
  mode_->setObjectName(QStringLiteral("game_character.preview.mode"));
  mode_->setAccessibleName(QStringLiteral("Mode"));
  mode_->addItem(QStringLiteral("Live Mesh"), int(GameCharacterPreviewMode::live_mesh));
  mode_->addItem(QStringLiteral("Corrections"), int(GameCharacterPreviewMode::corrections));
  mode_->setFixedWidth(140);
  bind_attribute_help(mode_, QStringLiteral("game_character.preview.mode"));
  bar->addWidget(mode_);
  bar->addSpacing(10);
  drift_ = new MixedStateCheckBox(QStringLiteral("Drift"), bar_, true);
  drift_->setObjectName(QStringLiteral("game_character.preview.drift"));
  drift_->setChecked(true);
  bind_attribute_help(drift_, QStringLiteral("game_character.preview.drift"));
  bar->addWidget(drift_);
  bar->addSpacing(10);
  auto* show_label = caption(QStringLiteral("Show"), bar_);
  show_label->setObjectName(QStringLiteral("gameCharacterPreviewShowLabel"));
  bar->addWidget(show_label);
  show_ = new QComboBox(bar_);
  show_->setObjectName(QStringLiteral("game_character.preview.show"));
  show_->setAccessibleName(QStringLiteral("Show"));
  show_->addItem(QStringLiteral("Game"));
  show_->addItem(QStringLiteral("Vecto"));
  show_->setFixedWidth(100);
  bind_attribute_help(show_, QStringLiteral("game_character.preview.show"));
  bar->addWidget(show_);
  bar->addStretch(1);
  layout->addWidget(bar_);

  // The drift line and the legend.
  state_row_ = new QWidget(this);
  state_row_->setObjectName(QStringLiteral("gameCharacterPreviewState"));
  auto* state = new QHBoxLayout(state_row_);
  state->setContentsMargins(0, 0, 0, 0);
  state->setSpacing(14);
  drift_line_ = new QLabel(state_row_);
  drift_line_->setObjectName(QStringLiteral("game_character.preview.drift_line"));
  // PREVIEW-POLISH: one line of a fixed height. A wrapped line changed its height with the text while
  // playing, so every such frame laid the page out again and resized the view under the picture.
  drift_line_->setWordWrap(false);
  drift_line_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  drift_line_->setMinimumWidth(0);
  bind_attribute_help(drift_line_, QStringLiteral("game_character.preview.drift_line"));
  state->addWidget(drift_line_, 1);
  legend_ = new QWidget(state_row_);
  legend_->setObjectName(QStringLiteral("game_character.preview.legend"));
  bind_attribute_help(legend_, QStringLiteral("game_character.preview.legend"));
  auto* legend = new QHBoxLayout(legend_);
  legend->setContentsMargins(0, 0, 0, 0);
  legend->setSpacing(8);
  QFont small = font();
  small.setPixelSize(12);
  auto* zero = caption(QStringLiteral("0"), legend_);
  zero->setFont(small);
  legend->addWidget(zero);
  legend->addWidget(new DriftRamp(legend_));
  legend_limit_ = caption(QString(), legend_);
  legend_limit_->setFont(small);
  legend->addWidget(legend_limit_);
  legend->addWidget(new DriftDot(legend_));
  auto* more = caption(QStringLiteral("more"), legend_);
  more->setFont(small);
  legend->addWidget(more);
  state->addWidget(legend_);
  layout->addWidget(state_row_);

  play_timer_ = new QTimer(this);
  connect(play_timer_, &QTimer::timeout, this, [this] { advance_play(); });
  connect(action_, qOverload<int>(&QComboBox::activated), this, [this] {
    stop_play();
    const QSignalBlocker block(frame_);
    frame_->setValue(0);
    fill_blend_to();  // GAME-042: every other Action
    update_controls();
    fit_view(true);  // PREVIEW-POLISH: the whole new Action in view
  });
  // GAME-042: a new blend starts at frame 0; a new Mix keeps the frame.
  crossfade_timer_ = new QTimer(this);
  crossfade_timer_->setSingleShot(true);
  crossfade_timer_->setInterval(250);
  connect(crossfade_timer_, &QTimer::timeout, this, [this] { start_crossfade(); });
  connect(blend_to_, qOverload<int>(&QComboBox::activated), this, [this] {
    stop_play();
    const QSignalBlocker block(frame_);
    frame_->setValue(0);
    update_controls();
    fit_view(true);  // PREVIEW-POLISH: both Actions in view
  });
  connect(mix_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] {
    update_controls();
    fit_view(false);
  });
  connect(frame_, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this] { show_frame(); });
  connect(mode_, qOverload<int>(&QComboBox::activated), this, [this] {
    update_controls();
    fit_view(false);
  });
  // PREVIEW-POLISH: a Skin picked here is shown at once (its own export), the document unchanged.
  connect(skin_, qOverload<int>(&QComboBox::activated), this, [this] {
    const core::Uuid picked{skin_->currentData().toString().toStdString()};
    // The document's own Active Skin needs no override (a fitted export of it stays usable).
    if (picked == seen_active_skin_) skin_override_.reset();
    else skin_override_ = picked;
    ensure_preview();
    update_controls();
  });
  // A document Active Skin change (from Attributes or a script) refreshes the preview too.
  skin_watch_ = new QTimer(this);
  skin_watch_->setInterval(300);
  connect(skin_watch_, &QTimer::timeout, this, [this] { watch_active_skin(); });
  connect(drift_, &QCheckBox::toggled, this, [this] { show_frame(); });
  // Show keeps the zoom and the frame, so the difference blinks in place.
  connect(show_, qOverload<int>(&QComboBox::activated), this, [this] { update_controls(); });
  connect(play_, &QToolButton::clicked, this, [this] { toggle_play(); });
  connect(fit_, &QPushButton::clicked, this, [this] {
    if (fit_requested) fit_requested();
  });
  update_controls();
}

GameCharacterPreviewPage::~GameCharacterPreviewPage() {
  worker_.request_stop();
  crossfade_worker_.request_stop();  // GAME-042
}

GameCharacterPreviewPage::Key GameCharacterPreviewPage::current_key() const {
  const auto revision = editor_.session.document_open() ? editor_.session.document().mutation_revision() : 0;
  return {revision, root_, excluded_, skin_override_};
}

void GameCharacterPreviewPage::set_target(const application::GameCharacterPlan& plan, const core::Uuid& root,
                                          std::set<std::string> excluded) {
  if (root != root_) skin_override_.reset();  // PREVIEW-POLISH: another character shows its Active Skin
  plan_ = plan;
  root_ = root;
  excluded_ = std::move(excluded);
  fill_skins();
  ensure_preview();
  update_controls();
}

void GameCharacterPreviewPage::set_fitted(std::uint64_t revision, const core::Uuid& root,
                                          const std::set<std::string>& excluded,
                                          std::shared_ptr<application::GameCharacterPreview> preview) {
  // The window's export shows the document's Active Skin: no Skin picked here.
  receive(Key{revision, root, excluded, std::nullopt}, std::move(preview), {}, true);
}

void GameCharacterPreviewPage::set_running(bool running, const QString& state) {
  running_ = running;
  if (running) stop_play();
  if (running) empty_text_->setText(state);
  update_controls();
  if (!running) ensure_preview();
}

void GameCharacterPreviewPage::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  skin_watch_->start();  // PREVIEW-POLISH
  fill_skins();
  ensure_preview();
  update_controls();
}

void GameCharacterPreviewPage::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  // A live theme change: the legend repaints and the view takes the new interface colours.
  if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange) {
    legend_->update();
    show_frame();
  }
}

// The preview's own export: once per unchanged document, without fitting corrections.
void GameCharacterPreviewPage::ensure_preview() {
  if (!isVisible() || running_) return;
  if (root_.empty() || !editor_.session.document_open()) {
    preview_.reset();
    key_.reset();
    failure_.clear();
    return;
  }
  const auto key = current_key();
  if ((key_ && *key_ == key) || (pending_ && *pending_ == key)) return;
  if (!plan_.exportable()) {
    preview_.reset();
    key_ = key;
    failure_ = QStringLiteral("Refused rows block the preview. Change them or leave them out in the Report.");
    return;
  }
  application::GameCharacterSnapshot snapshot;
  try {
    snapshot = application::capture_game_character(editor_, root_);
  } catch (const std::exception& error) {
    preview_.reset();
    key_ = key;
    failure_ = QString::fromUtf8(error.what());
    return;
  }
  snapshot.excluded = excluded_;
  snapshot.rasterizer = lottie_rasterizer();
  snapshot.fit_corrections = false;
  apply_skin(snapshot);  // PREVIEW-POLISH
  auto scenes = application::collect_game_character_preview_scenes(snapshot);
  pending_ = key;
  if (worker_.joinable()) {
    worker_.request_stop();
    worker_.join();
  }
  worker_ = std::jthread([self = QPointer<GameCharacterPreviewPage>(this), snapshot = std::move(snapshot),
                          scenes = std::move(scenes), key](std::stop_token stop) mutable {
    std::shared_ptr<application::GameCharacterPreview> preview;
    QString failure;
    try {
      const auto exported = application::export_game_character(std::move(snapshot), stop);
      if (!exported.files)
        failure = QStringLiteral("Refused rows block the preview. Change them or leave them out in the Report.");
      else
        preview = application::GameCharacterPreview::build(exported, std::move(scenes), stop);
    } catch (const std::exception& error) {
      failure = QString::fromUtf8(error.what());
    }
    if (stop.stop_requested()) return;
    QMetaObject::invokeMethod(qApp, [self, key, preview = std::move(preview), failure]() mutable {
      if (self) self->receive(key, std::move(preview), failure, false);
    }, Qt::QueuedConnection);
  });
}

void GameCharacterPreviewPage::receive(Key key, std::shared_ptr<application::GameCharacterPreview> preview,
                                       QString failure, bool fitted) {
  if (!fitted && pending_ && *pending_ == key) pending_.reset();
  // A fitted preview of this document stays: the preview's own export carries no corrections.
  if (!fitted && fitted_ && key_ && *key_ == key) return;
  if (key != current_key()) {  // the document changed meanwhile: prepare it again
    ensure_preview();
    update_controls();
    return;
  }
  const bool new_character = !key_ || key_->root != key.root;
  key_ = key;
  fitted_ = fitted && preview;
  failure_ = failure;
  preview_ = std::move(preview);
  atlas_.reset();
  if (preview_) {
    std::vector<renderer::GameCharacterAtlasImages::Page> pages;
    for (const auto& page : preview_->pages()) pages.push_back({page.width, page.height, page.rgba8});
    atlas_ = std::make_shared<const renderer::GameCharacterAtlasImages>(pages, preview_->premultiplied());
  }
  fill_actions();
  update_controls();
  // PREVIEW-POLISH: a new character fits its whole Action; the same one keeps a zoomed or panned view.
  if (preview_) fit_view(new_character);
}

void GameCharacterPreviewPage::fill_actions() {
  const auto current = action_->currentText();
  const QSignalBlocker block(action_);
  action_->clear();
  if (preview_)
    for (const auto& action : preview_->actions()) action_->addItem(QString::fromStdString(action.name));
  const auto index = action_->findText(current);
  action_->setCurrentIndex(index >= 0 ? index : 0);
  fill_blend_to();  // GAME-042
}

// GAME-042: None, then every Action but the one chosen; the choice stays while its Action does.
void GameCharacterPreviewPage::fill_blend_to() {
  const auto current = blend_to_->currentIndex() > 0 ? blend_to_->currentText() : QString();
  const QSignalBlocker block(blend_to_);
  blend_to_->clear();
  blend_to_->addItem(QStringLiteral("None"), -1);
  const auto from = chosen_action();
  if (preview_)
    for (std::size_t index = 0; index < preview_->actions().size(); ++index)
      if (!from || index != *from)
        blend_to_->addItem(QString::fromStdString(preview_->actions()[index].name), int(index));
  const auto kept = current.isEmpty() ? -1 : blend_to_->findText(current);
  blend_to_->setCurrentIndex(kept > 0 ? kept : 0);
}

std::optional<application::GameCharacterPreviewBlend> GameCharacterPreviewPage::chosen_blend() const {
  const auto from = chosen_action();
  const auto to = blend_to_->currentData().toInt();
  if (!preview_ || !from || to < 0 || std::size_t(to) >= preview_->actions().size()) return std::nullopt;
  return application::GameCharacterPreviewBlend{*from, std::size_t(to), mix_->value()};
}

namespace {
// A frame number as the transition line shows it: whole, or with one decimal.
QString frame_number(double frame) {
  const double whole = std::round(frame);
  return std::abs(frame - whole) < 0.05 ? QString::number(whole, 'f', 0) : QString::number(frame, 'f', 1);
}
}  // namespace

// "walk frames 0–24, then run from frame 24; the crossfade runs over frames 24–29."
QString GameCharacterPreviewPage::transition_text(const application::GameCharacterPreviewBlend& blend) const {
  const auto span = preview_->transition(blend);
  const auto from = QString::fromStdString(preview_->actions()[blend.from].name);
  const auto to = QString::fromStdString(preview_->actions()[blend.to].name);
  const auto start = frame_number(span.switch_frame);
  auto line = QStringLiteral("%1 frames 0–%2, then %3 from frame %2").arg(from, start, to);
  if (span.crossfade_end > span.switch_frame)
    line += QStringLiteral("; the crossfade runs over frames %1–%2.").arg(start, frame_number(span.crossfade_end));
  else
    line += QStringLiteral(" without a crossfade.");
  return line;
}

// GAME-042: Vecto's crossfade of the chosen blend is prepared once the choice rests a moment.
void GameCharacterPreviewPage::request_crossfade() {
  const auto blend = chosen_blend();
  if (!blend || !(blend->mix > 0) || !preview_ || running_ || !isVisible() || !key_ || *key_ != current_key() ||
      preview_->crossfade_reference(*blend) || (crossfade_pending_ && *crossfade_pending_ == *blend)) {
    if (!blend || !(blend->mix > 0)) crossfade_timer_->stop();
    return;
  }
  crossfade_timer_->start();
}

void GameCharacterPreviewPage::start_crossfade() {
  const auto blend = chosen_blend();
  if (!blend || !(blend->mix > 0) || !preview_ || running_ || !key_ || *key_ != current_key() ||
      preview_->crossfade_reference(*blend))
    return;
  application::GameCharacterSnapshot snapshot;
  try {
    snapshot = application::capture_game_character(editor_, root_);
  } catch (const std::exception& error) {
    auto failed = std::make_shared<application::GameCharacterCrossfade>();
    failed->failure = error.what();
    preview_->set_crossfade_reference(*blend, std::move(failed));
    show_frame();
    return;
  }
  snapshot.excluded = excluded_;
  apply_skin(snapshot);  // PREVIEW-POLISH: Vecto's crossfade shows the preview's Skin too
  crossfade_pending_ = *blend;
  if (crossfade_worker_.joinable()) {
    crossfade_worker_.request_stop();
    crossfade_worker_.join();
  }
  crossfade_worker_ = std::jthread([self = QPointer<GameCharacterPreviewPage>(this), snapshot = std::move(snapshot),
                                    preview = preview_, blend = *blend](std::stop_token stop) mutable {
    auto crossfade = application::build_game_character_crossfade(std::move(snapshot), *preview, blend, stop);
    if (stop.stop_requested() || !crossfade) return;
    QMetaObject::invokeMethod(qApp, [self, preview, blend, crossfade = std::move(crossfade)]() mutable {
      if (!self) return;
      if (self->crossfade_pending_ && *self->crossfade_pending_ == blend) self->crossfade_pending_.reset();
      // A preview replaced meanwhile (the document changed) prepares its own.
      if (self->preview_ != preview) return;
      preview->set_crossfade_reference(blend, std::move(crossfade));
      self->update_controls();
    }, Qt::QueuedConnection);
  });
}

GameCharacterPreviewMode GameCharacterPreviewPage::chosen_mode() const {
  return static_cast<GameCharacterPreviewMode>(mode_->currentData().toInt());
}

std::optional<std::size_t> GameCharacterPreviewPage::chosen_action() const {
  if (!preview_ || action_->currentIndex() < 0 || std::size_t(action_->currentIndex()) >= preview_->actions().size())
    return std::nullopt;
  return std::size_t(action_->currentIndex());
}

void GameCharacterPreviewPage::set_empty(const QString& text, bool fit_button) {
  empty_text_->setText(text);
  fit_->setVisible(fit_button);
  stack_->setCurrentIndex(1);
  canvas_->set_input(std::nullopt);
}

void GameCharacterPreviewPage::update_controls() {
  // Mode follows the character's Deformation; only Both lets it switch.
  const auto deformation = plan_.settings.deformation;
  const bool both = deformation == core::GameCharacterDeformation::both;
  if (!both) {
    const QSignalBlocker block(mode_);
    mode_->setCurrentIndex(deformation == core::GameCharacterDeformation::corrections ? 1 : 0);
  }
  mode_->setEnabled(both && !running_);
  action_->setEnabled(!running_ && action_->count() > 0);
  // Corrections (and Delta Mush, GAME-014) are what the fit writes: the preview never starts it.
  bool fittable = false;
  for (const auto& binding : plan_.bindings) fittable = fittable || binding.corrections || binding.delta_mush;
  bool mush = false;
  for (const auto& binding : plan_.bindings) mush = mush || binding.delta_mush;
  const bool needs_fit = preview_ && !fitted_ && fittable &&
                         (chosen_mode() == GameCharacterPreviewMode::corrections || mush);
  const bool picture = preview_ && !running_ && !needs_fit;
  bar_->setVisible(!running_ && preview_);
  state_row_->setVisible(picture);
  drift_->setVisible(!needs_fit);
  show_->setVisible(!needs_fit);
  if (auto* label = bar_->findChild<QLabel*>(QStringLiteral("gameCharacterPreviewShowLabel"))) label->setVisible(!needs_fit);
  drift_->setEnabled(show_->currentIndex() == 0);
  const auto action = chosen_action();
  auto frames = preview_ && action ? preview_->actions()[*action].frames : 1;
  // GAME-042: a blend's Frame runs over the whole transition; Mix waits, keeping its value, for one.
  blend_to_->setEnabled(!running_ && blend_to_->count() > 1);
  const auto blend = chosen_blend();
  mix_field_->setEnabled(!running_ && blend.has_value());
  if (blend) frames = preview_->transition(*blend).frames;
  {
    const QSignalBlocker block(frame_);
    frame_->setMaximum(std::max(0.0, double(frames) - 1));
  }
  play_->setEnabled(action.has_value() && frames > 1);
  if (running_) {
    fit_->setVisible(false);
    stack_->setCurrentIndex(1);
    canvas_->set_input(std::nullopt);
    return;
  }
  if (!preview_) {
    const bool preparing = pending_.has_value() && failure_.isEmpty();
    set_empty(preparing ? QStringLiteral("Preparing the preview …") : failure_, false);
    return;
  }
  if (needs_fit) {
    set_empty(QStringLiteral("Corrections are fitted when you export, or now."), true);
    return;
  }
  stack_->setCurrentIndex(0);
  show_frame();
  request_crossfade();  // GAME-042
}

void GameCharacterPreviewPage::show_frame() {
  if (!preview_ || running_ || stack_->currentIndex() != 0) return;
  auto mode = chosen_mode();
  if (!preview_->has_mode(mode) && !preview_->modes().empty()) mode = preview_->modes().front();
  const auto action = chosen_action();
  const auto frame = static_cast<std::uint32_t>(std::max(0.0, frame_->value()));
  const auto blend = chosen_blend();  // GAME-042: the mixer's crossfade of two Actions
  auto picture = blend ? preview_->blend_picture(mode, *blend, frame) : preview_->picture(mode, action, frame);
  const bool vecto = show_->currentIndex() == 1;
  const double device_scale = canvas_->devicePixelRatioF();

  renderer::GameCharacterPreviewInput input;
  input.atlas = atlas_;
  input.draws.reserve(picture.draws.size());
  for (const auto& draw : picture.draws) input.draws.push_back({draw.page, draw.blend, draw.first_index, draw.index_count});
  input.show_vecto = vecto;
  input.vecto_scene = picture.scene;
  input.world_to_character = picture.world_to_character;
  input.show_drift = drift_->isChecked() && !vecto;
  input.tolerance = preview_->tolerance();
  // The worst vertex of this frame; its number is drawn when it lies beyond the Tolerance.
  std::int64_t worst = -1;
  for (std::size_t v = 0; v < picture.drift.size(); ++v)
    if (picture.drift[v] >= 0 && (worst < 0 || picture.drift[v] > picture.drift[std::size_t(worst)])) worst = std::int64_t(v);
  input.worst = worst;
  if (worst >= 0 && picture.drift[std::size_t(worst)] > input.tolerance)
    input.worst_label = text_image(drift_text(picture.drift[std::size_t(worst)]) + QStringLiteral(" px"),
                                   bright_color(this), device_scale);
  input.workspace = canvas_theme_palette().workspace[0];
  input.accent = core_color(accent_color(this));
  input.bright = core_color(bright_color(this));
  const auto name = action ? QString::fromStdString(preview_->actions()[*action].name) : QString();
  const auto shown = vecto ? QStringLiteral("Vecto") : QStringLiteral("Game");
  auto tag = action ? QStringLiteral("%1 · frame %2 of %3").arg(shown).arg(frame).arg(name)
                    : QStringLiteral("%1 · rest pose").arg(shown);
  if (blend) {
    // GAME-042: "Game · frame 27 · walk 45 % → run 55 %" inside the crossfade, else the Action playing.
    const auto to_name = QString::fromStdString(preview_->actions()[blend->to].name);
    const auto to_share = int(std::lround(picture.blend_share * 100));
    if (picture.crossfade)
      tag = QStringLiteral("%1 · frame %2 · %3 %4 % → %5 %6 %")
                .arg(shown).arg(frame).arg(name).arg(100 - to_share).arg(to_name).arg(to_share);
    else
      tag = QStringLiteral("%1 · frame %2 · %3").arg(shown).arg(frame).arg(picture.blend_share > 0.5 ? to_name : name);
  }
  input.tag = text_image(tag, secondary_color(this), device_scale);
  input.vertices = std::move(picture.vertices);
  input.indices = std::move(picture.indices);
  input.drift = std::move(picture.drift);
  canvas_->set_input(std::move(input));

  // The drift line: this frame's worst point, then the Action's.
  const auto& largest = picture.largest;
  QString line = largest.measured
      ? QStringLiteral("Frame %1: largest drift %2 px (%3).").arg(frame).arg(drift_text(largest.drift))
            .arg(QString::fromStdString(largest.part))
      : QStringLiteral("Frame %1: nothing to compare.").arg(frame);
  if (blend && !largest.measured && picture.crossfade) {
    // GAME-042: inside the crossfade the frame is compared with Vecto's own crossfade of the two.
    const auto crossfade = preview_->crossfade_reference(*blend);
    if (!crossfade)
      line = QStringLiteral("Frame %1: Vecto's crossfade is being prepared …").arg(frame);
    else if (!crossfade->failure.empty())
      line = QStringLiteral("Frame %1: not compared. %2").arg(frame).arg(QString::fromStdString(crossfade->failure));
  }
  const bool transition_line = blend && !drift_->isChecked();
  legend_->setVisible(!transition_line);
  if (transition_line) {
    // GAME-042: with Drift off the line says which frames belong to which Action.
    drift_line_->setText(transition_text(*blend));
    drift_line_->setToolTip(attribute_tooltip(QStringLiteral("game_character.preview.transition")));
    return;
  }
  if (action && !blend) {
    const auto worst_action = preview_->action_drift(mode, *action);
    if (worst_action.measured)
      line += QStringLiteral(" %1: %2 px at frame %3.").arg(name).arg(drift_text(worst_action.drift))
                  .arg(worst_action.frame);
  }
  drift_line_->setText(line);
  // The line's description, then the point the largest drift is at.
  auto tip = attribute_tooltip(QStringLiteral("game_character.preview.drift_line"));
  if (largest.measured)
    tip += QStringLiteral("\nLargest on frame %1: point %2 of %3.").arg(frame).arg(largest.vertex + 1)
               .arg(QString::fromStdString(largest.part));
  drift_line_->setToolTip(tip);
  legend_limit_->setText(drift_text(preview_->tolerance()) + QStringLiteral(" px"));
}

void GameCharacterPreviewPage::toggle_play() {
  if (play_timer_->isActive()) return stop_play();
  const auto action = chosen_action();
  if (!preview_ || !action) return;
  const auto& played = preview_->actions()[*action];
  auto frames = played.frames;
  auto rate = played.frame_rate;
  if (const auto blend = chosen_blend()) {  // GAME-042: the whole transition, at the first Action's rate
    const auto span = preview_->transition(*blend);
    frames = span.frames;
    rate = span.frame_rate;
  }
  if (frame_->value() >= double(frames) - 1) {
    const QSignalBlocker block(frame_);
    frame_->setValue(0);
    show_frame();
  }
  play_timer_->start(std::max(1, int(std::lround(1000.0 / std::max(1.0, rate)))));
  set_icon_button(play_, u"pause", QString(), {16, 16});
}

void GameCharacterPreviewPage::stop_play() {
  if (!play_timer_->isActive()) return;
  play_timer_->stop();
  set_icon_button(play_, u"play", QString(), {16, 16});
}

// Plays the Action, on repeat when its Loop is on.
void GameCharacterPreviewPage::advance_play() {
  const auto action = chosen_action();
  if (!preview_ || !action || !isVisible()) return stop_play();
  const auto& played = preview_->actions()[*action];
  auto frames = played.frames;
  auto loop = played.loop;
  if (const auto blend = chosen_blend()) {  // GAME-042: a blend repeats when the Action blended to loops
    const auto span = preview_->transition(*blend);
    frames = span.frames;
    loop = span.loop;
  }
  auto next = frame_->value() + 1;
  if (next > double(frames) - 1) {
    if (!loop) return stop_play();
    next = 0;
  }
  frame_->setValue(next);
}

// PREVIEW-POLISH --------------------------------------------------------------------------------------

// Every vertex the game draws over the frames shown: the Action, or the whole blend (both Actions).
core::Rect GameCharacterPreviewPage::shown_bounds() {
  if (!preview_) return {};
  auto mode = chosen_mode();
  if (!preview_->has_mode(mode) && !preview_->modes().empty()) mode = preview_->modes().front();
  double left = 1e300, top = 1e300, right = -1e300, bottom = -1e300;
  const auto add = [&](const application::GameCharacterPreviewPicture& picture) {
    for (std::size_t i = 0; i + 1 < picture.vertices.size(); i += 8) {
      const double x = picture.vertices[i], y = picture.vertices[i + 1];
      if (!std::isfinite(x) || !std::isfinite(y)) continue;
      left = std::min(left, x);
      right = std::max(right, x);
      top = std::min(top, y);
      bottom = std::max(bottom, y);
    }
  };
  const auto action = chosen_action();
  if (const auto blend = chosen_blend()) {
    const auto frames = preview_->transition(*blend).frames;
    for (std::uint32_t frame = 0; frame < frames; ++frame) add(preview_->blend_picture(mode, *blend, frame));
  } else if (action) {
    const auto frames = std::max<std::uint32_t>(1, preview_->actions()[*action].frames);
    for (std::uint32_t frame = 0; frame < frames; ++frame) add(preview_->picture(mode, action, frame));
  } else {
    add(preview_->picture(mode, std::nullopt, 0));
  }
  if (!(right >= left) || !(bottom >= top)) return preview_->rest_bounds();
  return {left, top, right - left, bottom - top};
}

// `always`: fit now (a new character, Action or blend); otherwise only a view not zoomed or panned.
void GameCharacterPreviewPage::fit_view(bool always) {
  if (!preview_ || running_) return;
  const auto bounds = shown_bounds();
  if (always) canvas_->fit(bounds);
  else canvas_->set_fit_bounds(bounds);
  show_frame();  // the bounds posed other frames: pose the one shown again
}

void GameCharacterPreviewPage::fill_skins() {
  std::vector<std::pair<core::Uuid, std::string>> skins;
  core::Uuid active;
  if (!root_.empty() && editor_.session.document_open())
    if (const auto* definition = editor_.session.document().characters.find(root_)) {
      for (const auto& skin : definition->game_export.skins) skins.emplace_back(skin.id, skin.name);
      active = definition->game_export.active_skin;
    }
  seen_skins_ = skins;
  seen_active_skin_ = active;
  // A picked Skin that is gone shows the Active Skin again.
  if (skin_override_ && !skin_override_->empty() &&
      std::ranges::none_of(skins, [&](const auto& skin) { return skin.first == *skin_override_; }))
    skin_override_.reset();
  if (skin_override_ && *skin_override_ == active) skin_override_.reset();
  const QSignalBlocker block(skin_);
  skin_->clear();
  skin_->addItem(QStringLiteral("None"), QString());
  for (const auto& [id, name] : skins) skin_->addItem(QString::fromStdString(name), QString::fromStdString(id.text()));
  const auto shown = skin_override_.value_or(active);
  const auto index = skin_->findData(QString::fromStdString(shown.text()));
  skin_->setCurrentIndex(index >= 0 ? index : 0);
  skin_field_->setVisible(!skins.empty());
}

// The document's Active Skin (or its Skins) changed: the list follows and the preview shows it.
void GameCharacterPreviewPage::watch_active_skin() {
  if (!isVisible()) {
    skin_watch_->stop();
    return;
  }
  std::vector<std::pair<core::Uuid, std::string>> skins;
  core::Uuid active;
  if (!root_.empty() && editor_.session.document_open())
    if (const auto* definition = editor_.session.document().characters.find(root_)) {
      for (const auto& skin : definition->game_export.skins) skins.emplace_back(skin.id, skin.name);
      active = definition->game_export.active_skin;
    }
  if (skins == seen_skins_ && active == seen_active_skin_) return;
  fill_skins();
  ensure_preview();
  update_controls();
}

void GameCharacterPreviewPage::apply_skin(application::GameCharacterSnapshot& snapshot) const {
  if (skin_override_) application::set_game_character_preview_skin(snapshot, *skin_override_);
}

}  // namespace vecto::ui::windows
