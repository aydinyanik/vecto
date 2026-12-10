#include "paint_color_sets.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QPointer>
#include <QtCore/QStandardPaths>
#include <QtCore/QTimer>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

namespace {

using application::ColorSetColor;
using application::ColorSets;

struct State final {
  ColorSets sets;
  bool loaded{};
  bool applying{};  // The sets are writing the brush: no sync back.
  std::vector<std::pair<QPointer<QObject>, std::function<void()>>> listeners;
  QTimer* save_timer{};
};

State& state() {
  static State instance;
  return instance;
}

std::filesystem::path sets_file() {
  const auto override = qEnvironmentVariable("VECTO_COLOR_SETS_PATH");
  if (!override.isEmpty()) return std::filesystem::path(override.toStdWString());
  return std::filesystem::path(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation).toStdWString()) /
         "color-sets.txt";
}

void save_now() {
  auto& current = state();
  if (!current.loaded) return;
  std::error_code error;
  const auto file = sets_file();
  std::filesystem::create_directories(file.parent_path(), error);
  const auto temporary = std::filesystem::path(file).concat(".tmp");
  {
    std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
    stream << current.sets.serialize();
    if (!stream) return;
  }
  std::filesystem::rename(temporary, file, error);
}

void schedule_save() {
  auto& current = state();
  if (!current.save_timer) {
    auto* application = QCoreApplication::instance();
    if (!application) return;
    current.save_timer = new QTimer(application);
    current.save_timer->setSingleShot(true);
    current.save_timer->setInterval(1000);
    QObject::connect(current.save_timer, &QTimer::timeout, [] { save_now(); });
    QObject::connect(application, &QCoreApplication::aboutToQuit, [] {
      if (state().save_timer && state().save_timer->isActive()) save_now();
    });
  }
  current.save_timer->start();
}

void notify() {
  auto& listeners = state().listeners;
  std::erase_if(listeners, [](const auto& entry) { return !entry.first; });
  // A listener may add another; iterate over a copy.
  const auto copy = listeners;
  for (const auto& [owner, listener] : copy)
    if (owner && listener) listener();
  schedule_save();
}

// Paints with the color in use without reporting it back as a pick.
void apply_ink() {
  auto& current = state();
  const auto ink = current.sets.ink();
  auto brush = paint_field_brush();
  if (brush.color == ink.color && brush.swatch == ink.swatch) return;
  brush.color = ink.color;
  brush.swatch = ink.swatch;
  current.applying = true;
  set_paint_field_brush(brush);
  current.applying = false;
}

ColorSetColor ink_of(const PaintFieldBrush& brush) { return {brush.color, brush.swatch}; }

QString toggle_message(ColorSets::Toggle result) {
  if (result != ColorSets::Toggle::full) return {};
  return QStringLiteral("A Color Set holds up to %1 colors. Remove one first.")
      .arg(application::kColorSetMaximumColors);
}

}  // namespace

const ColorSets& paint_color_sets() { return state().sets; }

void add_paint_color_sets_listener(QObject* owner, std::function<void()> listener) {
  state().listeners.emplace_back(owner, std::move(listener));
}

void load_paint_color_sets() {
  auto& current = state();
  if (current.loaded) return;
  current.loaded = true;
  std::ifstream stream(sets_file(), std::ios::binary);
  if (stream) {
    std::stringstream text;
    text << stream.rdbuf();
    current.sets = ColorSets::parse(text.str());
  }
  // A first session starts from the current brush color.
  if (current.sets.sets().empty() && current.sets.loose_active()) {
    (void)current.sets.ink_changed(ink_of(paint_field_brush()));
    return;
  }
  apply_ink();
}

void sync_paint_color_sets(const PaintFieldBrush& brush) {
  auto& current = state();
  if (current.applying || !current.loaded) return;
  if (current.sets.ink_changed(ink_of(brush))) notify();
}

void set_paint_field_brush_in_place(PaintFieldBrush brush) {
  auto& current = state();
  current.applying = true;
  set_paint_field_brush(std::move(brush));
  current.applying = false;
  if (!current.loaded) return;
  const auto ink = ink_of(paint_field_brush());
  // A color already elsewhere in the set selects that color instead.
  if (current.sets.edit_active(ink) || current.sets.ink_changed(ink)) notify();
}

void update_paint_color_sets(const std::function<bool(ColorSets&)>& operation) {
  load_paint_color_sets();
  if (!operation(state().sets)) return;
  apply_ink();
  notify();
}

QString apply_paint_color_set_toggle(const std::function<ColorSets::Toggle(ColorSets&)>& operation) {
  load_paint_color_sets();
  const auto result = operation(state().sets);
  if (result == ColorSets::Toggle::full) return toggle_message(result);
  apply_ink();
  notify();
  return {};
}

QString toggle_paint_color_set(core::Color color, core::Uuid swatch) {
  return apply_paint_color_set_toggle([&](ColorSets& sets) { return sets.toggle({color, swatch}); });
}

QString add_paint_color_set_variant(const ColorSetColor& original, const PaintFieldBrush& adjusted) {
  return apply_paint_color_set_toggle([&](ColorSets& sets) { return sets.add_variant(original, ink_of(adjusted)); });
}

void sample_paint_color_set_to_loose(const ColorSetColor& original, const PaintFieldBrush& sampled) {
  update_paint_color_sets([&](ColorSets& sets) {
    (void)sets.edit_active(original);
    (void)sets.ink_changed(ink_of(sampled));
    return true;
  });
}

}  // namespace vecto::ui::windows
