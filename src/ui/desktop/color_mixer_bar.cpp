#include "color_mixer_bar.hpp"

#include "color_mixer_presets.hpp"
#include "color_mixer_relight.hpp"
#include "color_mixer_strip.hpp"

#include "../windows/paint_color_sets.hpp"
#include "../windows/drawing_thumbnails.hpp"
#include "../windows/hotkey_preferences.hpp"
#include "../windows/paint_field_brush.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/product_dialog.hpp"
#include "../windows/swatch_drop.hpp"
#include "../windows/swatch_link_ui.hpp"
#include "../windows/ui_icons.hpp"
#include "vecto/core/color_animation.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/swatch_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <QtCore/QPointer>
#include <QtCore/QRandomGenerator>
#include <QtCore/QStandardPaths>
#include <QtGui/QAction>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace vecto_desktop {
namespace {
namespace core = vecto::core;
namespace app = vecto::application;
using namespace vecto::ui::windows;

// Strip size in logical pixels: as tall as the upper row's controls, ten times as wide.
constexpr int kStripHeight = 48, kStripWidth = kStripHeight * 10, kButton = kStripHeight / 2;
const QString kDefaultPreset = QStringLiteral("Skin Tones");

std::filesystem::path saved_directory() { return color_mixer_directory() / "saved"; }

// A saved mixer's file is its name; characters that cannot appear in file names are replaced.
std::filesystem::path saved_file(const QString& name) {
  QString stem = name.trimmed();
  for (auto& c : stem)
    if (QStringLiteral("/\\\\:*?\"<>|").contains(c) || c.unicode() < 32) c = QLatin1Char('_');
  return saved_directory() / (stem + QStringLiteral(".vmix")).toStdWString();
}

QStringList saved_names() {
  QStringList names;
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator(saved_directory(), error))
    if (entry.is_regular_file() && entry.path().extension() == ".vmix")
      names.push_back(QString::fromStdWString(entry.path().stem().wstring()));
  names.sort(Qt::CaseInsensitive);
  return names;
}

std::uint64_t fresh_seed() { return QRandomGenerator::global()->generate64() | 1U; }

}  // namespace

std::filesystem::path color_mixer_directory() {
  const auto override = qEnvironmentVariable("VECTO_COLOR_MIXER_PATH");
  if (!override.isEmpty()) return std::filesystem::path(override.toStdWString());
  return std::filesystem::path(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation).toStdWString()) /
         L"color-mixers";
}

ColorMixerBar::ColorMixerBar(DesktopShell& shell, QWidget* parent)
    : QFrame(parent), shell_(shell), editor_(shell.editor()),
      thumbnails_(std::make_unique<ColorMixerPresetThumbnails>()) {
  setObjectName(QStringLiteral("ColorMixerBar"));
  setAccessibleName(QStringLiteral("Color Mixer"));
  hide();
  // Loading the mixer brush takes a moment; do it before the first stroke needs it.
  warm_ = std::async(std::launch::async, [] { app::prepare_color_mixer(); });
  save_timer_.setSingleShot(true);
  save_timer_.setInterval(1500);
  connect(&save_timer_, &QTimer::timeout, this, [this] { save_current(); });

  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(2);
  const auto column = [&](QToolButton* top, QToolButton* bottom) {
    auto* stack = new QVBoxLayout;
    stack->setContentsMargins(0, 0, 0, 0);
    stack->setSpacing(0);
    stack->addWidget(top);
    stack->addWidget(bottom);
    row->addLayout(stack);
  };
  menu_button_ = make_button(u"align-justify", QStringLiteral("Mixer menu: presets, saved mixers, Mix from Canvas, Relight"),
                             QStringLiteral("ColorMixerMenu"));
  add_button_ = make_button(u"plus", QStringLiteral("Add Current Color"), QStringLiteral("ColorMixerAdd"));
  column(menu_button_, add_button_);

  ColorMixerStrip::Callbacks callbacks;
  callbacks.ink = [] { return paint_field_brush().color; };
  callbacks.pick = [this](core::Color color, core::Uuid swatch, bool final) { pick(color, swatch, final); };
  callbacks.toggle_color_set = [this](core::Color color, core::Uuid swatch) {
    // A Make Swatch pin adds its swatch, so fills link to it, like a plain pick.
    const auto& document = editor_.session.document();
    const auto* found = swatch.empty() ? nullptr : document.swatches.find_swatch(swatch);
    if (found) color = core::sampled_swatch_color(document, swatch, editor_.timeline.current_frame()).value_or(found->color);
    const bool link = found && found->type != core::SwatchType::plain;
    const auto message = toggle_paint_color_set(color, link ? swatch : core::Uuid{});
    if (!message.isEmpty()) {
      shell_.show_warning(message);
      return;
    }
    editor_.swatches.note_recent_color(color);
  };
  callbacks.changed = [this] { changed(); };
  callbacks.dropped_color = [this](const QMimeData* mime) { return dragged_color(mime, editor_.session.document()); };
  callbacks.context_menu = [this](QPoint global, std::optional<std::pair<int, int>> cell) { show_cell_menu(global, cell); };
  callbacks.swatch_name = [this](const core::Uuid& id) {
    const auto* swatch = editor_.session.document().swatches.find_swatch(id);
    return swatch ? swatch_display_name(*swatch) : QString{};
  };
  strip_ = new ColorMixerStrip(mixer_, std::move(callbacks), this);
  strip_->setFixedSize(kStripWidth, kStripHeight);
  row->addWidget(strip_);

  // A mode, not an action: one full-height toggle beside the paint.
  wet_button_ = make_button(u"droplet",
                            QStringLiteral("Wet: drags blend with the paint they cross (Wet Paint Mixer brush). "
                                           "Off: a soft brush lays clean color"),
                            QStringLiteral("ColorMixerWet"));
  wet_button_->setCheckable(true);
  wet_button_->setFixedHeight(kStripHeight);
  row->addWidget(wet_button_);

  grid_button_ = make_button(u"grid-2x2", QStringLiteral("Grid view: exact colors in cells"), QStringLiteral("ColorMixerGrid"));
  value_button_ = make_button(u"contrast", QStringLiteral("Value view: lightness in gray"), QStringLiteral("ColorMixerValue"));
  grid_button_->setCheckable(true);
  value_button_->setCheckable(true);
  column(grid_button_, value_button_);
  remix_button_ = make_button(u"repeat-2", QStringLiteral("Remix: rearrange the same colors"), QStringLiteral("ColorMixerRemix"));
  clear_button_ = make_button(u"trash-2", QStringLiteral("Clear the mixer"), QStringLiteral("ColorMixerClear"));
  column(remix_button_, clear_button_);
  undo_button_ = make_button(u"undo-2", QStringLiteral("Undo in the mixer · Ctrl+Z over the mixer"), QStringLiteral("ColorMixerUndoButton"));
  redo_button_ = make_button(u"redo-2", QStringLiteral("Redo in the mixer"), QStringLiteral("ColorMixerRedoButton"));
  column(undo_button_, redo_button_);
  setFixedSize(kButton + 2 + kStripWidth + 4 * (2 + kButton), kStripHeight);

  connect(add_button_, &QToolButton::clicked, this, [this] {
    mixer_.add_dab(mixer_.open_spot(), paint_field_brush().color, mixer_.view.brush_radius);
    changed();
  });
  const auto toggle_grid = [this] { mixer_.view.grid = !mixer_.view.grid; changed(); };
  const auto toggle_value = [this] { mixer_.view.value = !mixer_.view.value; changed(); };
  const auto toggle_wet = [this] { mixer_.view.wet = !mixer_.view.wet; changed(); };
  connect(wet_button_, &QToolButton::clicked, this, toggle_wet);
  connect(grid_button_, &QToolButton::clicked, this, toggle_grid);
  connect(value_button_, &QToolButton::clicked, this, toggle_value);
  connect(remix_button_, &QToolButton::clicked, this, [this] { remix(); });
  connect(clear_button_, &QToolButton::clicked, this, [this] { mixer_.clear(); changed(); });
  connect(undo_button_, &QToolButton::clicked, this, [this] { if (mixer_.undo()) changed(); });
  connect(redo_button_, &QToolButton::clicked, this, [this] { if (mixer_.redo()) changed(); });
  connect(menu_button_, &QToolButton::clicked, this, [this] {
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("ColorMixerMenuPopup"));
    populate_menu(menu);
    menu.exec(menu_button_->mapToGlobal(QPoint(0, menu_button_->height())));
  });

  // Assignable shortcuts, unassigned by default; they work while the mixer shows.
  const auto command = [this](const char* id, const QString& title, std::function<void()> run) {
    auto* action = new QAction(title, this);
    action->setObjectName(QString::fromLatin1(id));
    action->setToolTip(title);
    connect(action, &QAction::triggered, this, [run = std::move(run)] { run(); });
    addAction(action);
    hotkeys().bind_action(action, QStringLiteral("Color Mixer"), HotkeyScope::tools);
  };
  command("ColorMixerToggleGrid", QStringLiteral("Toggle Mixer Grid View"), toggle_grid);
  command("ColorMixerToggleValue", QStringLiteral("Toggle Mixer Value View"), toggle_value);
  command("ColorMixerToggleWet", QStringLiteral("Toggle Mixer Wet Paint"), toggle_wet);
  command("ColorMixerRemixCommand", QStringLiteral("Remix Mixer"), [this] { remix(); });
  command("ColorMixerUndo", QStringLiteral("Undo in Mixer"), [this] { if (mixer_.undo()) changed(); });
  command("ColorMixerRedo", QStringLiteral("Redo in Mixer"), [this] { if (mixer_.redo()) changed(); });

  ColorMixerRelightBar::Callbacks relight;
  relight.preview = [this](const app::ColorMixerRelight& settings) {
    if (!relight_base_) return;
    mixer_ = *relight_base_;
    mixer_.relight(settings);
    strip_->refresh();
  };
  relight.apply = [this] { finish_relight(true); };
  relight.cancel = [this] { finish_relight(false); };
  relight.save_new = [this] {
    if (!relight_base_) return;
    auto relit = *relight_base_;
    relit.relight(relight_->settings());
    save_mixer_as(relit);
    finish_relight(false);
  };
  relight_ = new ColorMixerRelightBar(std::move(relight), &shell_.canvas());
}

ColorMixerBar::~ColorMixerBar() {
  if (relight_base_) mixer_ = *relight_base_;
  if (loaded_) save_current();
}

QToolButton* ColorMixerBar::make_button(QStringView icon, const QString& tooltip, const QString& name) {
  auto* button = new QToolButton(this);
  button->setObjectName(name);
  set_icon_button(button, icon, tooltip, {14, 14});
  button->setFixedSize(kButton, kButton);
  button->setAutoRaise(true);
  return button;
}

void ColorMixerBar::set_active(bool active) {
  if (!active && relight_base_) finish_relight(false);
  if (active) ensure_loaded();
  setVisible(active);
  if (active) raise();
}

void ColorMixerBar::place(int x) {
  setGeometry(x, 8, width(), height());
  if (!relight_->isHidden())
    relight_->setGeometry(12, 56, std::min(relight_->sizeHint().width(), std::max(220, shell_.canvas().width() - 24)), 38);
}

void ColorMixerBar::ensure_loaded() {
  if (loaded_) return;
  loaded_ = true;
  thumbnails_->start();
  try {
    mixer_ = app::read_color_mixer(color_mixer_directory() / "current.vmix");
  } catch (const std::exception&) {
    // First use (or an unreadable file): start from a preset rather than bare board.
    if (warm_.valid()) warm_.wait();
    (void)app::generate_color_mixer(mixer_, kDefaultPreset.toStdString(), 1);
  }
  sync_buttons();
}

void ColorMixerBar::changed() {
  sync_buttons();
  strip_->refresh();
  save_timer_.start();
}

void ColorMixerBar::sync_buttons() {
  grid_button_->setChecked(mixer_.view.grid);
  value_button_->setChecked(mixer_.view.value);
  wet_button_->setChecked(mixer_.view.wet);
  remix_button_->setEnabled(!mixer_.origin.cel);
  undo_button_->setEnabled(mixer_.can_undo());
  redo_button_->setEnabled(mixer_.can_redo());
}

void ColorMixerBar::save_current() {
  save_timer_.stop();
  try {
    app::write_color_mixer(relight_base_ ? *relight_base_ : mixer_, color_mixer_directory() / "current.vmix");
  } catch (const std::exception& error) {
    shell_.show_warning(QStringLiteral("Could not save the Color Mixer: %1").arg(QString::fromUtf8(error.what())));
  }
}

void ColorMixerBar::pick(core::Color color, const core::Uuid& swatch, bool final) {
  auto brush = paint_field_brush();
  brush.color = color;
  brush.swatch = {};
  // A Make Swatch pin picks its swatch, so fills link to it (docs/features/fill.md).
  if (!swatch.empty()) {
    const auto& document = editor_.session.document();
    if (const auto* found = document.swatches.find_swatch(swatch)) {
      brush.color = core::sampled_swatch_color(document, swatch, editor_.timeline.current_frame()).value_or(found->color);
      if (found->type != core::SwatchType::plain) brush.swatch = swatch;
    }
  }
  // An Alt-drag previews colors live; only the color it ends on becomes recent.
  if (final) editor_.swatches.note_recent_color(brush.color);
  set_paint_field_brush(brush);
}

void ColorMixerBar::remix() {
  if (!app::remix_color_mixer(mixer_, fresh_seed())) {
    shell_.show_status(mixer_.origin.cel ? QStringLiteral("Cel Shading rows have nothing to remix")
                                         : QStringLiteral("The mixer is empty"));
    return;
  }
  changed();
}

void ColorMixerBar::adopt(const app::ColorMixer& other) {
  mixer_.checkpoint();
  mixer_.set_paint(other.paint());
  mixer_.set_pins(other.pins());
  mixer_.origin = other.origin;
  mixer_.view = other.view;
  mixer_.name = other.name;
}

void ColorMixerBar::populate_menu(QMenu& menu) {
  const auto add = [&](QMenu& target, const QString& text, std::function<void()> run, bool enabled = true) {
    auto* action = target.addAction(text);
    action->setEnabled(enabled);
    connect(action, &QAction::triggered, this, [run = std::move(run)] { run(); });
    return action;
  };
  auto* presets = menu.addMenu(QStringLiteral("Presets"));
  presets->setObjectName(QStringLiteral("ColorMixerPresetsMenu"));
  const bool preset_paint = !mixer_.origin.cel && mixer_.origin.colors.empty();
  add_color_mixer_presets(*presets, *thumbnails_, preset_paint ? mixer_.origin.preset : std::string{},
                          [this](const std::string& name) {
                            (void)app::generate_color_mixer(mixer_, name, 1);
                            mixer_.name = name;
                            changed();
                          });
  auto* mixers = menu.addMenu(QStringLiteral("My Mixers"));
  const auto names = saved_names();
  for (const auto& name : names)
    add(*mixers, name, [this, name] {
      try {
        auto loaded = app::read_color_mixer(saved_file(name));
        loaded.name = name.toStdString();
        adopt(loaded);
        changed();
      } catch (const std::exception& error) {
        shell_.show_warning(QStringLiteral("Could not open the mixer: %1").arg(QString::fromUtf8(error.what())));
      }
    });
  if (names.isEmpty()) add(*mixers, QStringLiteral("No saved mixers"), {}, false);
  mixers->addSeparator();
  add(*mixers, QStringLiteral("Save Mixer As…"), [this] { save_mixer_as(mixer_); });
  add(*mixers, QStringLiteral("Rename Mixer…"), [this] { rename_mixer(); }, !names.isEmpty());
  add(*mixers, QStringLiteral("Delete Mixer…"), [this] { delete_mixer(); }, !names.isEmpty());
  menu.addSeparator();
  add(menu, QStringLiteral("Mix from Canvas"), [this] { mix_from_canvas(); });
  add(menu, QStringLiteral("Relight…"), [this] { start_relight(); });
  auto* cel = menu.addMenu(QStringLiteral("Cel Shading"));
  add(*cel, QStringLiteral("From Current Mixer"), [this] {
    const int columns = app::ColorMixer::grid_columns(std::max(mixer_.view.rows, 3));
    std::vector<core::Color> bases;
    for (const auto& swatch : app::color_mixer_palette(mixer_, std::size_t(std::clamp(columns / 2, 1, 15))))
      bases.push_back(swatch.color);
    cel_shading(std::move(bases));
  });
  cel->addSeparator();
  add_color_mixer_presets(*cel, *thumbnails_, {},
                          [this](const std::string& name) { cel_shading(app::color_mixer_preset_colors(name)); },
                          std::max(mixer_.view.rows, 3));
  menu.addSeparator();
  auto* rows = menu.addMenu(QStringLiteral("Grid Rows"));
  for (int count = app::kColorMixerMinimumRows; count <= app::kColorMixerMaximumRows; ++count) {
    auto* action = add(*rows, QString::number(count), [this, count] { mixer_.view.rows = count; changed(); });
    action->setCheckable(true);
    action->setChecked(mixer_.view.rows == count);
  }
  add(menu, QStringLiteral("Undo"), [this] { if (mixer_.undo()) changed(); }, mixer_.can_undo());
  add(menu, QStringLiteral("Redo"), [this] { if (mixer_.redo()) changed(); }, mixer_.can_redo());
  add(menu, QStringLiteral("Clear"), [this] { mixer_.clear(); changed(); });
}

void ColorMixerBar::show_cell_menu(QPoint global, std::optional<std::pair<int, int>> cell) {
  QMenu menu(this);
  menu.setObjectName(QStringLiteral("ColorMixerCellMenu"));
  if (cell) {
    const auto [column, row] = *cell;
    const int rows = mixer_.view.rows;
    const auto* pinned = mixer_.pin_at(rows, column, row);
    const auto color = mixer_.cell_color(rows, column, row);
    if (pinned) {
      connect(menu.addAction(QStringLiteral("Unpin")), &QAction::triggered, this, [this, rows, column, row] {
        mixer_.unpin(rows, column, row);
        changed();
      });
    } else {
      auto* pin = menu.addAction(QStringLiteral("Pin Color"));
      pin->setEnabled(color.has_value());
      connect(pin, &QAction::triggered, this, [this, rows, column, row, color] {
        if (color) mixer_.pin(rows, column, row, *color);
        changed();
      });
    }
    auto* swatch = menu.addAction(QStringLiteral("Make Swatch"));
    swatch->setEnabled(color.has_value() && !(pinned && !pinned->swatch.empty()));
    connect(swatch, &QAction::triggered, this, [this, column, row] { make_swatch(column, row); });
    menu.addSeparator();
  }
  populate_menu(menu);
  menu.exec(global);
}

bool ColorMixerBar::claims_history(bool redo) {
  if (!isVisible() || !strip_->underMouse()) return false;
  if (redo ? mixer_.redo() : mixer_.undo()) changed();
  return true;
}

void ColorMixerBar::make_swatch(int column, int row) {
  const int rows = mixer_.view.rows;
  const auto color = mixer_.cell_color(rows, column, row);
  if (!color) return;
  core::Uuid created;
  const auto result = editor_.swatches.create_swatch("Mixer " + core::color_hex(*color), *color,
                                                     core::SwatchType::global, {}, &created);
  if (!result.ok) { shell_.show_warning(QString::fromStdString(result.message)); return; }
  mixer_.pin(rows, column, row, *color, created);
  shell_.sync_panels({});
  changed();
}

void ColorMixerBar::mix_from_canvas() {
  auto& canvas = shell_.canvas();
  const auto& scene = editor_.frame.scene();
  const auto board = std::ranges::find(scene.artboards, editor_.session.active_artboard_id(),
                                       &core::EvaluatedArtboard::id);
  const auto rasterize = DrawingThumbnails::installed_rasterizer();
  if (board == scene.artboards.end() || !rasterize) {
    shell_.show_status(QStringLiteral("Mix from Canvas needs an active artboard"));
    return;
  }
  // The artboard's visible area in world space; a turned view takes its bounds.
  const QRectF view(canvas.rect());
  const std::array corners{canvas.world_point_for_view(view.topLeft()), canvas.world_point_for_view(view.topRight()),
                           canvas.world_point_for_view(view.bottomLeft()),
                           canvas.world_point_for_view(view.bottomRight())};
  double left = corners[0].x, top = corners[0].y, right = left, bottom = top;
  for (const auto& corner : corners) {
    left = std::min(left, corner.x);
    top = std::min(top, corner.y);
    right = std::max(right, corner.x);
    bottom = std::max(bottom, corner.y);
  }
  const auto& paper = board->world_bounds;
  left = std::max(left, paper.x);
  top = std::max(top, paper.y);
  right = std::min(right, paper.x + paper.width);
  bottom = std::min(bottom, paper.y + paper.height);
  const core::Rect frame{left, top, right - left, bottom - top};
  const auto on_screen = canvas.view_bounds_for_world(frame).intersected(view);
  if (frame.width <= 0 || frame.height <= 0 || on_screen.width() < 4 || on_screen.height() < 4) {
    shell_.show_status(QStringLiteral("Mix from Canvas needs the artboard in view"));
    return;
  }
  // One bounded one-shot raster of the artwork alone: a transparent paper and no
  // transparency checker, so empty pixels and the artboard background read as
  // transparent and the palette extraction skips them.
  constexpr double kPixels = 128.0 * 128.0;
  const int width = std::clamp(int(std::lround(std::sqrt(kPixels * frame.width / frame.height))), 1, 1024);
  const int height = std::clamp(int(std::lround(kPixels / width)), 1, 1024);
  auto artwork_only = *board;
  artwork_only.color = core::Color{0.0, 0.0, 0.0, 0.0};
  const auto items = scene.items.view();
  const auto pixels = rasterize(artwork_only, frame, std::vector<core::DrawItem>(items.begin(), items.end()),
                                width, height);
  const double scale = std::min(width / frame.width, height / frame.height);
  std::vector<core::Color> colors;
  colors.reserve(pixels.size());
  for (int y = 0; y < height && !pixels.empty(); ++y)
    for (int x = 0; x < width; ++x) {
      const auto& pixel = pixels[std::size_t(y) * std::size_t(width) + std::size_t(x)];
      if (!(pixel[3] > 0)) continue;
      // A turned view leaves corners of the world box off screen.
      const core::Point world{frame.x + (x + .5) / scale, frame.y + (y + .5) / scale};
      if (!canvas.view_rotation().identity() && !view.contains(canvas.view_point_for_world(world))) continue;
      const double alpha = pixel[3];
      colors.push_back(core::Color{pixel[0] / alpha, pixel[1] / alpha, pixel[2] / alpha, std::min(alpha, 1.0),
                                   core::ColorSpace::linear_srgb});
    }
  auto palette = app::extract_color_mixer_palette(colors);
  if (palette.empty()) {
    shell_.show_status(QStringLiteral("No artwork colors in view to mix"));
    return;
  }
  app::generate_color_mixer(mixer_, std::move(palette), fresh_seed());
  mixer_.name = "Canvas";
  changed();
}

void ColorMixerBar::cel_shading(std::vector<core::Color> bases) {
  if (bases.empty()) { shell_.show_status(QStringLiteral("The mixer is empty")); return; }
  app::generate_cel_shading(mixer_, std::move(bases));
  changed();
}

void ColorMixerBar::start_relight() {
  if (relight_base_) return;
  relight_base_ = mixer_;
  relight_->reset();
  relight_->show();
  relight_->raise();
  place(x());
  relight_->setFocus(Qt::OtherFocusReason);
}

void ColorMixerBar::finish_relight(bool keep) {
  if (!relight_base_) return;
  const auto settings = relight_->settings();
  mixer_ = std::move(*relight_base_);
  relight_base_.reset();
  if (keep) {
    mixer_.checkpoint();
    mixer_.relight(settings);
  }
  relight_->hide();
  changed();
}

void ColorMixerBar::save_mixer_as(const app::ColorMixer& mixer) {
  const auto name = prompt_text(window(), QStringLiteral("Save Mixer"), QStringLiteral("Name"),
                                QString::fromStdString(mixer.name), QStringLiteral("Save"));
  if (!name || name->trimmed().isEmpty()) return;
  const auto file = saved_file(*name);
  if (std::filesystem::exists(file) &&
      !confirm_action(window(), QStringLiteral("Replace Mixer"),
                      QStringLiteral("A mixer named “%1” already exists. Replace it?").arg(name->trimmed()),
                      QStringLiteral("Replace"), ProductDialog::ButtonRole::destructive))
    return;
  auto copy = mixer;
  copy.name = name->trimmed().toStdString();
  try {
    app::write_color_mixer(copy, file);
    if (&mixer == &mixer_) mixer_.name = copy.name;
    shell_.show_status(QStringLiteral("Saved mixer “%1”").arg(name->trimmed()));
  } catch (const std::exception& error) {
    shell_.show_warning(QStringLiteral("Could not save the mixer: %1").arg(QString::fromUtf8(error.what())));
  }
}

void ColorMixerBar::rename_mixer() {
  const auto names = saved_names();
  const auto from = prompt_choice(window(), QStringLiteral("Rename Mixer"), QStringLiteral("Mixer"), names);
  if (!from) return;
  const auto to = prompt_text(window(), QStringLiteral("Rename Mixer"), QStringLiteral("New name"), *from,
                              QStringLiteral("Rename"));
  if (!to || to->trimmed().isEmpty() || *to == *from) return;
  std::error_code error;
  if (std::filesystem::exists(saved_file(*to))) {
    shell_.show_warning(QStringLiteral("A mixer named “%1” already exists").arg(to->trimmed()));
    return;
  }
  std::filesystem::rename(saved_file(*from), saved_file(*to), error);
  if (error) shell_.show_warning(QStringLiteral("Could not rename the mixer: %1").arg(QString::fromStdString(error.message())));
}

void ColorMixerBar::delete_mixer() {
  const auto names = saved_names();
  const auto name = prompt_choice(window(), QStringLiteral("Delete Mixer"), QStringLiteral("Mixer"), names, 0,
                                  QStringLiteral("Delete"));
  if (!name) return;
  if (!confirm_action(window(), QStringLiteral("Delete Mixer"),
                      QStringLiteral("Delete the saved mixer “%1”? This cannot be undone.").arg(*name),
                      QStringLiteral("Delete"), ProductDialog::ButtonRole::destructive))
    return;
  std::error_code error;
  std::filesystem::remove(saved_file(*name), error);
  if (error) shell_.show_warning(QStringLiteral("Could not delete the mixer: %1").arg(QString::fromStdString(error.message())));
}

}  // namespace vecto_desktop
