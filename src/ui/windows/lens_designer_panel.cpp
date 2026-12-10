#include "lens_designer_panel.hpp"
#include "attribute_help.hpp"
#include "drawing_thumbnails.hpp"
#include "lens_designer_preview.hpp"
#include "lens_flare_effect_controls.hpp"
#include "lens_flare_element_controls.hpp"
#include "lens_flare_solo.hpp"
#include "lens_flare_texture_thumbnails.hpp"
#include "spectral_light_selection.hpp"
#include "swatch_chip_grid.hpp"
#include "renderer/canvas_background_palette.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include "window_header.hpp"
#include "../../renderer/lens_flare_preview.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluated_lens_flare.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtCore/QMimeData>
#include <QtCore/QSignalBlocker>
#include <QtGui/QPainter>
#include <QtWidgets/QBoxLayout>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLabel>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QToolButton>
#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::ui::windows {
namespace {
std::function<void(const core::EffectSelection&)>& opener() {
  static std::function<void(const core::EffectSelection&)> installed;
  return installed;
}

QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }

// The Library's reading order: Lens Orbs beside Ring, Chroma Fan beside Multi-Streak, so
// neither sits below the column's fold. A chip's index is a position here, not a kind.
using LibraryKind = core::LensFlareElementKind;
constexpr std::array<LibraryKind, core::kLensFlareElementKinds> kLibraryOrder{
    LibraryKind::glow,      LibraryKind::streak,       LibraryKind::ghost_chain, LibraryKind::lens_dirt,
    LibraryKind::ring,      LibraryKind::lens_orbs,    LibraryKind::hoop,        LibraryKind::multi_streak,
    LibraryKind::chroma_fan, LibraryKind::iris,        LibraryKind::starburst,   LibraryKind::glint,
    LibraryKind::sparkle,   LibraryKind::shimmer,      LibraryKind::caustic,     LibraryKind::textured,
    LibraryKind::moon};

// One element kind alone, drawn once by the production flare shader (square crop
// around the light). Element kinds are fixed artwork: never themed.
QImage kind_thumbnail(core::LensFlareElementKind kind) {
  static std::array<QImage, core::kLensFlareElementKinds> images;
  auto& image = images[std::size_t(kind)];
  if (image.isNull()) {
    // The preview frames a 16:9 artboard with the light at (0.3, 0.3); the square
    // crop spans the light and the Lens Center, where axis kinds sit.
    constexpr int width = 240;
    constexpr int height = 135;
    constexpr int side = 120;
    auto settings = core::default_lens_flare();
    settings.intensity = 2.5;  // thumbnails read at chip size
    settings.elements = {core::make_lens_flare_element(kind)};
    // Every kind but a glow reads better with its light: a faint glow behind it.
    if (kind != core::LensFlareElementKind::glow) {
      auto glow = core::make_lens_flare_element(core::LensFlareElementKind::glow);
      glow.amount = .25;
      settings.elements.insert(settings.elements.begin(), std::move(glow));
    }
    const auto pixels = renderer::render_lens_flare_preview(settings, width, height, core::Color{10, 12, 20, 255});
    if (pixels.size() == std::size_t(width * height * 4)) {
      const QImage full(pixels.data(), width, height, width * 4, QImage::Format_RGBA8888);
      image = full.copy(45, 7, side, side);
    }
  }
  return image;
}

// The evaluated flare of `effect` in the published frame (its frame, light, centre).
const core::EvaluatedLensFlare* evaluated_flare(const core::EditorServices& editor, const core::Uuid& effect) {
  for (const auto& item : editor.frame.scene().items)
    for (const auto& style : item.style_program)
      for (const auto& value : style.effects)
        if (value.effect == effect && value.type == core::EffectType::lens_flare && value.lens_flare_render.data)
          return value.lens_flare_render.data.get();
  return nullptr;
}

// A wide designer's library and stack columns scroll on their own, so the preview
// between them always fits the visible panel.
QScrollArea* column_scroll(QWidget* parent, const char* name) {
  auto* scroll = new QScrollArea(parent);
  scroll->setObjectName(QString::fromLatin1(name));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll->setStyleSheet(standard_scrollbar_theme());
  // A fold's divider spans this column, not the whole panel it sits in.
  scroll->viewport()->setProperty("attributeDividerInset", 1);
  return scroll;
}

QToolButton* toggle(QWidget* parent, const char* name, QStringView icon, const QString& label, const QString& help) {
  auto* button = new QToolButton(parent);
  button->setObjectName(QString::fromLatin1(name));
  button->setCheckable(true);
  button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  set_icon_button(button, icon, label, {16, 16});
  button->setText(label);
  bind_attribute_help(button, help);
  return button;
}
} // namespace

void set_lens_designer_opener(std::function<void(const core::EffectSelection&)> install) {
  opener() = std::move(install);
}

void place_lens_designer(QWidget& designer, const QWidget& window) {
  if (!designer.isHidden()) return;
  const bool placed = designer.property("lensDesignerPlaced").toBool();
  designer.setProperty("lensDesignerPlaced", true);
  if (placed && QGuiApplication::screenAt(designer.geometry().center())) return;
  // `window` may be embedded: centre over the top-level window that holds it.
  const auto* top = window.window();
  auto* screen = top->screen() ? top->screen() : QGuiApplication::primaryScreen();
  if (!screen) return;
  const QRect available = screen->availableGeometry();
  QRect over = top->frameGeometry().intersected(available);
  if (over.isEmpty()) over = available;
  QRect frame(QPoint{}, QSize(std::min(1180, std::max(640, over.width() - 80)),
                              std::min(720, std::max(420, over.height() - 80))).boundedTo(available.size()));
  frame.moveCenter(over.center());
  frame.moveLeft(std::clamp(frame.left(), available.left(), available.right() + 1 - frame.width()));
  frame.moveTop(std::clamp(frame.top(), available.top(), available.bottom() + 1 - frame.height()));
  // Sized and placed while hidden, so the window maps once at its final geometry.
  designer.resize(frame.size());
  designer.move(frame.topLeft());
}

bool open_lens_designer(const core::EffectSelection& effect) {
  if (!opener()) return false;
  opener()(effect);
  return true;
}

LensDesignerPanel::LensDesignerPanel(core::EditorServices& editor, std::function<void()> changed,
                                     std::function<void(QString)> failed, QWidget* parent)
    // Window managers can reject minimize/maximize for dialog-class windows.
    : QDialog(parent, Qt::Window | Qt::WindowMinMaxButtonsHint), editor_(editor), changed_(std::move(changed)),
      failed_(std::move(failed)) {
  setObjectName(QStringLiteral("LensDesignerPanel"));
  setWindowTitle(QStringLiteral("Lens Designer"));
  setModal(false);
  setMinimumSize(420, 360);
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(6, 6, 6, 6);
  outer->setSpacing(5);
  empty_ = new QLabel(QStringLiteral("Choose Edit Lens… on a Lens Flare FX to design its elements here."), this);
  empty_->setObjectName(QStringLiteral("LensDesignerEmpty"));
  empty_->setWordWrap(true);
  empty_->setAlignment(Qt::AlignCenter);
  outer->addWidget(empty_, 1);

  scroll_ = new QScrollArea(this);
  scroll_->setObjectName(QStringLiteral("LensDesignerScroll"));
  scroll_->setWidgetResizable(true);
  scroll_->setFrameShape(QFrame::NoFrame);
  scroll_->setStyleSheet(standard_scrollbar_theme());
  auto* content = new QWidget(scroll_);
  content->setObjectName(QStringLiteral("LensDesignerColumns"));
  columns_ = new QBoxLayout(QBoxLayout::LeftToRight, content);
  columns_->setContentsMargins(0, 0, 0, 0);
  columns_->setSpacing(10);

  // Left: the element library.
  left_ = new QWidget(content);
  auto* left = new QVBoxLayout(left_);
  left->setContentsMargins(0, 0, 0, 0);
  left->setSpacing(5);
  auto* library_title = new QLabel(QStringLiteral("Library"), left_);
  left->addWidget(library_title);
  build_library();
  left->addWidget(library_);
  auto* textures_title = new QLabel(QStringLiteral("Textures"), left_);
  left->addWidget(textures_title);
  build_texture_library();
  left->addWidget(textures_);
  left->addStretch(1);
  left_scroll_ = column_scroll(content, "LensDesignerLibraryScroll");
  left_scroll_->setMinimumWidth(180);
  left_scroll_->setMaximumWidth(230);

  // Centre: the preview and its view options (none of them is saved).
  centre_ = new QWidget(content);
  auto* centre = new QVBoxLayout(centre_);
  centre->setContentsMargins(0, 0, 0, 0);
  centre->setSpacing(5);
  auto* bar = new QHBoxLayout;
  bar->setSpacing(5);
  background_combo_ = new QComboBox(centre_);
  background_combo_->setObjectName(QStringLiteral("LensDesignerBackground"));
  background_combo_->setAccessibleName(QStringLiteral("Preview background"));
  background_combo_->addItems({QStringLiteral("Current Frame"), QStringLiteral("Black"), QStringLiteral("Checker")});
  bind_attribute_help(background_combo_, QStringLiteral("effect.item.lens_flare.designer.background"));
  connect(background_combo_, qOverload<int>(&QComboBox::currentIndexChanged), this,
          [this](int index) { setBackground(Background(std::clamp(index, 0, 2))); });
  bar->addWidget(background_combo_);
  triggers_button_ = toggle(centre_, "LensDesignerShowTriggers", u"crosshair", QStringLiteral("Show Triggers"),
                            QStringLiteral("effect.item.lens_flare.designer.show_triggers"));
  connect(triggers_button_, &QToolButton::toggled, this, [this](bool on) {
    triggers_ = on;
    schedule();
  });
  bar->addWidget(triggers_button_);
  solo_button_ = toggle(centre_, "LensDesignerSoloSelected", u"scan", QStringLiteral("Solo Selected"),
                        QStringLiteral("effect.item.lens_flare.designer.solo_selected"));
  connect(solo_button_, &QToolButton::clicked, this, [this](bool on) {
    if (!effect_) return;
    const auto selected = selected_effect_component(*this, editor_, effect_->effect);
    LensFlareSolo::instance().solo_only(effect_->effect, on ? selected : std::nullopt);
  });
  bar->addWidget(solo_button_);
  auto* reset = new QToolButton(centre_);
  reset->setObjectName(QStringLiteral("LensDesignerResetLight"));
  set_icon_button(reset, u"undo-2", QStringLiteral("Reset Preview Light"), {16, 16});
  bind_attribute_help(reset, QStringLiteral("effect.item.lens_flare.designer.reset_light"));
  connect(reset, &QToolButton::clicked, this, [this] { setPreviewLight(std::nullopt); });
  bar->addWidget(reset);
  // Save as Preset…: the designed lens joins My Presets in the preset gallery (LF-3).
  auto* save = new QToolButton(centre_);
  save->setObjectName(QStringLiteral("LensDesignerSavePreset"));
  set_icon_button(save, u"bookmark-plus", QStringLiteral("Save as Preset\u2026"), {16, 16});
  bind_attribute_help(save, QStringLiteral("effect.item.lens_flare.save_preset"));
  connect(save, &QToolButton::clicked, this, [this] {
    if (controls_ && entry()) controls_->savePreset();
  });
  bar->addWidget(save);
  bar->addStretch(1);
  centre->addLayout(bar);
  preview_ = new LensDesignerPreview(centre_);
  bind_attribute_help(preview_, QStringLiteral("effect.item.lens_flare.designer.preview"));
  // Drags never render inside the mouse event: the overlays move at once and the
  // flare follows from the render worker (latest request wins).
  preview_->moved = [this](core::Point light) {
    preview_light_ = light;
    schedule();
  };
  preview_->released = [this] { schedule(); };
  preview_->reset = [this] { setPreviewLight(std::nullopt); };
  centre->addWidget(preview_, 1);
  centre_->setMinimumWidth(320);

  // Right: the inspector's element stack and attributes, through the same commands.
  right_ = new QWidget(content);
  auto* right = new QVBoxLayout(right_);
  right->setContentsMargins(0, 0, 0, 0);
  right->setSpacing(5);
  controls_ = new LensFlareEffectControls(editor_,
      [this](core::EffectType type) -> std::vector<core::EffectSelection> {
        if (type != core::EffectType::lens_flare || !effect_ || !entry()) return {};
        return {*effect_};
      },
      [this] {
        schedule();
        if (changed_) changed_();
      },
      [this] {
        schedule();
        if (changed_) changed_();
      },
      [this](QString message) {
        if (failed_) failed_(std::move(message));
      },
      right_, LensFlareEffectControls::Mode::designer);
  right->addWidget(controls_);
  right->addStretch(1);
  // A fixed width: the stack must not jump sideways when another element is selected.
  right_scroll_ = column_scroll(content, "LensDesignerStackScroll");
  right_scroll_->setFixedWidth(370);
  arrange();
  scroll_->setWidget(content);
  outer->addWidget(scroll_, 1);

  frames_ = new DrawingThumbnails(editor_, this);
  frames_->updated = [this] { schedule(); };
  render_pool_.setMaxThreadCount(1);
  render_timer_.setSingleShot(true);
  render_timer_.setInterval(0);
  connect(&render_timer_, &QTimer::timeout, this, [this] { render_preview(); });
  LensFlareSolo::instance().listen(this, [this] {
    if (effect_) {
      const auto selected = selected_effect_component(*this, editor_, effect_->effect);
      const QSignalBlocker blocker(solo_button_);
      solo_button_->setChecked(selected && LensFlareSolo::instance().any(effect_->effect) &&
                               LensFlareSolo::instance().soloed(effect_->effect, *selected));
    }
    schedule();
  });
  // The Render Settings title bar: window controls, header drag (keeping the grab
  // offset) and edge resizing; its title follows the window title.
  install_title_bar(*this);
  refresh();
}

LensDesignerPanel::~LensDesignerPanel() {
  render_pool_.clear();
  render_pool_.waitForDone();
}

void LensDesignerPanel::build_library() {
  library_ = new SwatchChipGrid({
      .hovered = {},
      // A click adds the kind at the end of the stack and selects it.
      .clicked = [this](int index, Qt::KeyboardModifiers) {
        if (index < 0 || std::size_t(index) >= kLibraryOrder.size()) return;
        if (controls_ && entry()) controls_->addElement(kLibraryOrder[std::size_t(index)]);
      },
      .activated = {},
      .context = {},
      .dropped = {},
      .drag = [](int index) -> QMimeData* {
        if (index < 0 || std::size_t(index) >= kLibraryOrder.size()) return nullptr;
        const auto kind = std::size_t(kLibraryOrder[std::size_t(index)]);
        auto* mime = new QMimeData;
        mime->setData(QString::fromLatin1(kLensFlareElementKindMime),
                      QByteArray::fromStdString(std::string(core::lens_flare_element_kind_names[kind])));
        return mime;
      },
      .help = QStringLiteral("effect.item.lens_flare.designer.library")}, false, left_);
  library_->setObjectName(QStringLiteral("LensDesignerLibrary"));
  library_->setAccessibleName(QStringLiteral("Lens element library"));
  bind_attribute_help(library_, QStringLiteral("effect.item.lens_flare.designer.library"));
  std::vector<SwatchChip> chips;
  for (const auto kind : kLibraryOrder) {
    SwatchChip chip;
    chip.source = SwatchChip::Source::resource;
    chip.name = text(core::lens_flare_element_kind_labels[std::size_t(kind)]);
    chip.thumbnail = kind_thumbnail(kind);
    chips.push_back(std::move(chip));
  }
  library_->setChips(std::move(chips), true, true);
}

void LensDesignerPanel::build_texture_library() {
  textures_ = new SwatchChipGrid({
      .hovered = {},
      // A click adds a Textured element of the texture at the end of the stack.
      .clicked = [this](int index, Qt::KeyboardModifiers) {
        if (controls_ && entry()) controls_->addElement(core::LensFlareElementKind::textured, index);
      },
      .activated = {},
      .context = {},
      .dropped = {},
      .drag = [](int index) -> QMimeData* {
        if (index < 0 || std::size_t(index) >= core::kLensFlareOpticalTextures) return nullptr;
        auto* mime = new QMimeData;
        const auto token = std::string(kLensFlareTexturedToken) +
            std::string(core::lens_flare_optical_texture_names[std::size_t(index)]);
        mime->setData(QString::fromLatin1(kLensFlareElementKindMime), QByteArray::fromStdString(token));
        return mime;
      },
      .help = QStringLiteral("effect.item.lens_flare.designer.textures")}, false, left_);
  textures_->setObjectName(QStringLiteral("LensDesignerTextures"));
  textures_->setAccessibleName(QStringLiteral("Lens texture library"));
  bind_attribute_help(textures_, QStringLiteral("effect.item.lens_flare.designer.textures"));
  std::vector<SwatchChip> chips;
  for (std::size_t index = 0; index < core::kLensFlareOpticalTextures; ++index) {
    SwatchChip chip;
    chip.source = SwatchChip::Source::resource;
    chip.name = text(core::lens_flare_optical_texture_labels[index]);
    chip.thumbnail = lens_flare_optical_thumbnail(index);
    chips.push_back(std::move(chip));
  }
  textures_->setChips(std::move(chips), true, true);
}

const core::EffectEntry* LensDesignerPanel::entry() const {
  if (!effect_) return nullptr;
  const auto* entries = editor_.session.displayed_document().effects.effect_entries(effect_->definition, effect_->effect);
  if (!entries) return nullptr;
  const auto found = std::ranges::find(*entries, effect_->effect, &core::EffectEntry::id);
  return found == entries->end() || found->type != core::EffectType::lens_flare ? nullptr : &*found;
}

void LensDesignerPanel::open(const core::EffectSelection& effect) {
  if (!effect_ || *effect_ != effect) preview_light_.reset();
  effect_ = effect;
  refresh();
}

void LensDesignerPanel::refresh() {
  const auto* value = entry();
  empty_->setVisible(!value);
  scroll_->setVisible(value);
  controls_->setEffect(value);
  if (value) {
    const auto& document = editor_.session.displayed_document();
    const auto owners = document.appearance.style_owners(effect_->definition);
    const auto owner = owners.empty() ? std::string_view{} : document.name_of(owners.front());
    // The shared title bar follows the window title.
    setWindowTitle(QStringLiteral("Lens Designer · ") +
                   (owner.empty() ? QStringLiteral("Lens Flare") : text(owner) + QStringLiteral(" · Lens Flare")));
  } else {
    setWindowTitle(QStringLiteral("Lens Designer"));
  }
  schedule();
}

void LensDesignerPanel::setPreviewLight(std::optional<core::Point> light) {
  preview_light_ = light;
  schedule();
}

void LensDesignerPanel::setBackground(Background background) {
  background_ = background;
  if (background_combo_->currentIndex() != int(background)) {
    const QSignalBlocker blocker(background_combo_);
    background_combo_->setCurrentIndex(int(background));
  }
  schedule();
}

void LensDesignerPanel::schedule() {
  if (!render_timer_.isActive()) render_timer_.start();
}

void LensDesignerPanel::renderNow() {
  render_timer_.stop();
  render_pool_.waitForDone();
  pending_.reset();
  auto request = preview_request();
  if (!request) return;
  // Synchronous for tests and callers that need the frame now; still the GPU path.
  const auto pixels = renderer::render_lens_flare_view(request->settings, request->frame, request->light,
      request->seconds, request->plate, request->size.width(), request->size.height());
  QImage image;
  if (pixels.size() == std::size_t(request->size.width()) * std::size_t(request->size.height()) * 4)
    image = QImage(pixels.data(), request->size.width(), request->size.height(), request->size.width() * 4,
                   QImage::Format_RGBA8888).copy();
  shown_ = request->generation;
  preview_->setImage(std::move(image), view_now_);
}

void LensDesignerPanel::resizeEvent(QResizeEvent* event) {
  QDialog::resizeEvent(event);
  arrange();
  schedule();
}

void LensDesignerPanel::arrange() {
  // A narrow designer stacks the library, preview and stack vertically and scrolls them
  // together. A wide one keeps the preview in view: the library and the stack scroll
  // in their own columns.
  const bool narrow = width() < 760;
  if (narrow_ && *narrow_ == narrow) return;
  narrow_ = narrow;
  while (auto* item = columns_->takeAt(0)) delete item;
  columns_->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
  if (narrow) {
    for (auto* scroll : {left_scroll_, right_scroll_}) {
      if (scroll->widget()) scroll->takeWidget();
      scroll->hide();
    }
    columns_->addWidget(left_);
    columns_->addWidget(centre_, 1);
    columns_->addWidget(right_);
    left_->show();
    right_->show();
  } else {
    left_scroll_->setWidget(left_);
    right_scroll_->setWidget(right_);
    columns_->addWidget(left_scroll_);
    columns_->addWidget(centre_, 1);
    columns_->addWidget(right_scroll_);
    left_scroll_->show();
    right_scroll_->show();
  }
  centre_->setMinimumHeight(narrow ? 240 : 0);
  // The library becomes a compact thumbnail grid (names on hover) when stacked.
  auto chips = library_->chips();
  library_->setChips(std::move(chips), !narrow, true);
  auto textures = textures_->chips();
  textures_->setChips(std::move(textures), !narrow, true);
}

QImage LensDesignerPanel::background_image(QSize size) const {
  QImage image(size, QImage::Format_RGBA8888);
  image.fill(Qt::black);
  if (background_ == Background::checker) {
    // The canvas's dark-workspace transparency grid. It stands for the artwork's
    // transparency (what Flare Only composites over), not interface chrome, so it
    // stays dark in every interface theme: a light flare must stay readable on it.
    const renderer::CanvasBackgroundPalette palette;
    const auto tone = [](const core::Color& c) {
      return QColor::fromRgbF(float(c.red), float(c.green), float(c.blue), 1.f);
    };
    const int cell = std::max(8, size.height() / 18);
    QPainter painter(&image);
    for (int y = 0; y < size.height(); y += cell)
      for (int x = 0; x < size.width(); x += cell)
        painter.fillRect(QRect(x, y, cell, cell), tone(palette.checker_dark[((x / cell) + (y / cell)) & 1]));
  } else if (background_ == Background::current_frame && effect_) {
    const auto& document = editor_.session.displayed_document();
    const auto owners = document.appearance.style_owners(effect_->definition);
    const auto* board = owners.empty() ? nullptr : document.owning_artboard(owners.front());
    if (board) {
      // Without this FX: the preview adds its own flare, so the frame must not show it twice.
      const auto pixmap = frames_->frame_thumbnail(board->id, editor_.timeline.current_frame(),
                                                   DrawingThumbnails::bucket(size.height()), effect_->effect);
      if (!pixmap.isNull()) {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawPixmap(QRect(QPoint(0, 0), size), pixmap);
      }
    }
  }
  return image;
}

std::optional<LensDesignerPanel::PreviewRequest> LensDesignerPanel::preview_request() {
  const auto* value = entry();
  if (!value || !preview_->isVisible()) return std::nullopt;
  const auto* flare = evaluated_flare(editor_, value->id);
  const auto& document = editor_.session.displayed_document();
  const auto owners = document.appearance.style_owners(effect_->definition);
  const auto* board = owners.empty() ? nullptr : document.owning_artboard(owners.front());
  PreviewRequest request;
  request.frame = flare ? flare->frame : core::Rect{0, 0, board ? board->width : 1920., board ? board->height : 1080.};
  const core::Point document_light = flare ? flare->light : core::Point{value->lens_flare.position_x,
                                                                         value->lens_flare.position_y};
  request.light = preview_light_.value_or(document_light);
  const core::Point center{request.frame.x + request.frame.width * .5 + value->lens_flare.center_offset_x,
                           request.frame.y + request.frame.height * .5 + value->lens_flare.center_offset_y};
  const double fps = board && board->timeline.fps > 0 ? board->timeline.fps : 30.;
  request.seconds = editor_.timeline.current_frame() / fps;

  // Pixels: the frame's box in the widget, at most 960 on the long edge.
  const auto box = preview_->frameRect();
  const double ratio = preview_->devicePixelRatioF();
  double scale = ratio;
  const double longest = std::max(box.width(), box.height()) * ratio;
  if (longest > 960) scale *= 960 / longest;
  request.size = QSize(std::max(1, int(std::lround(box.width() * scale))),
                       std::max(1, int(std::lround(box.height() * scale))));
  const auto background = background_image(request.size);
  request.plate.assign(background.constBits(), background.constBits() + background.sizeInBytes());
  // Solo is a view state: only the preview hides the elements it leaves out.
  request.settings = LensFlareSolo::instance().apply(value->id, value->lens_flare);
  request.generation = ++generation_;
  // The overlays follow the request at once; the image arrives from the worker.
  view_now_ = {request.frame, request.light, center, triggers_, preview_light_.has_value()};
  preview_->setView(view_now_);
  return request;
}

void LensDesignerPanel::render_preview() {
  auto request = preview_request();
  if (!request) return;
  if (rendering_) {
    pending_ = std::move(*request);
    return;
  }
  start_render(std::move(*request));
}

void LensDesignerPanel::start_render(PreviewRequest request) {
  rendering_ = true;
  // The job owns its inputs; the destructor waits for it, so `this` outlives it.
  render_pool_.start([this, request = std::move(request)] {
    const int width = request.size.width();
    const int height = request.size.height();
    const auto pixels = renderer::render_lens_flare_view(request.settings, request.frame, request.light,
                                                         request.seconds, request.plate, width, height);
    QImage image;
    if (pixels.size() == std::size_t(width) * std::size_t(height) * 4)
      image = QImage(pixels.data(), width, height, width * 4, QImage::Format_RGBA8888).copy();
    QMetaObject::invokeMethod(this, [this, generation = request.generation, image = std::move(image)]() mutable {
      rendered(generation, std::move(image));
    }, Qt::QueuedConnection);
  });
}

void LensDesignerPanel::rendered(std::uint64_t generation, QImage image) {
  rendering_ = false;
  // A newer frame (renderNow) may already show; an older one never replaces it.
  if (generation > shown_) {
    shown_ = generation;
    preview_->setImage(std::move(image), view_now_);
  }
  if (pending_) {
    auto next = std::move(*pending_);
    pending_.reset();
    start_render(std::move(next));
  }
}
} // namespace vecto::ui::windows
