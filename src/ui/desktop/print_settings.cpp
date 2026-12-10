#include "print_settings.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>
#include <stdexcept>

namespace vecto_desktop {
using namespace vecto;
namespace {
constexpr double mm = 72.0 / 25.4;
double numeric(const QJsonObject& p, const char* name, double fallback) {
  if (!p.contains(name)) return fallback;
  if (!p.value(name).isDouble() || !std::isfinite(p.value(name).toDouble()))
    throw std::runtime_error(std::string("Expected finite number: ") + name);
  return p.value(name).toDouble();
}
bool flag(const QJsonObject& p, const char* name, bool fallback) {
  if (!p.contains(name)) return fallback;
  if (!p.value(name).isBool()) throw std::runtime_error(std::string("Expected Boolean: ") + name);
  return p.value(name).toBool();
}
QString keyword(const QJsonObject& p, const char* name, const char* fallback) {
  if (!p.contains(name)) return QString::fromLatin1(fallback);
  if (!p.value(name).isString()) throw std::runtime_error(std::string("Expected keyword: ") + name);
  return p.value(name).toString();
}
}

application::PrintSettings read_print_settings(const QJsonObject& p) {
  application::PrintSettings settings;
  const auto integer = [&](const char* name, int fallback, int high) {
    const auto value = numeric(p, name, fallback);
    if (value < 1 || value > high || value != std::floor(value))
      throw std::runtime_error(std::string(name) + " must be a whole number in range");
    return static_cast<unsigned>(value);
  };
  const auto sides = keyword(p, "sides", "one-sided");
  if (sides == "one-sided") settings.sides = application::PrintSides::one_sided;
  else if (sides == "two-sided-long-edge") settings.sides = application::PrintSides::long_edge;
  else if (sides == "two-sided-short-edge") settings.sides = application::PrintSides::short_edge;
  else throw std::runtime_error("Choose one-sided, two-sided-long-edge or two-sided-short-edge");
  const auto scaling = keyword(p, "scaling", "shrink");
  if (scaling == "actual") settings.scaling = application::PrintScale::actual;
  else if (scaling == "shrink") settings.scaling = application::PrintScale::shrink;
  else if (scaling == "fit") settings.scaling = application::PrintScale::fit;
  else if (scaling == "custom") settings.scaling = application::PrintScale::custom;
  else throw std::runtime_error("Unknown scaling mode");
  settings.landscape = flag(p, "landscape", false);
  settings.percent = numeric(p, "percent", 100);
  settings.copies = integer("copies", 1, 999);
  settings.collate = flag(p, "collate", true);
  settings.reverse_order = flag(p, "reverse_order", false);
  settings.auto_rotate = flag(p, "auto_rotate", true);
  settings.rows = integer("rows", 1, 20);
  settings.columns = integer("columns", 1, 20);
  const auto layout = keyword(p, "layout", "grid");
  if (layout != "grid" && layout != "booklet" && layout != "paired_cards" && layout != "poster")
    throw std::runtime_error("Unknown print layout");
  settings.booklet = layout == "booklet";
  settings.paired_cards = layout == "paired_cards";
  settings.poster = layout == "poster";
  settings.poster_overlap = numeric(p, "poster_overlap_mm", 5) * mm;
  if (settings.poster_overlap < 0 || settings.poster_overlap > 100 * mm)
    throw std::runtime_error("Poster overlap must be between zero and 100 mm");
  if (p.contains("poster_tiles") && !p.value("poster_tiles").isArray())
    throw std::runtime_error("Poster tiles must be an array of one-based tile numbers");
  const auto tiles = p.value("poster_tiles").toArray();
  if (tiles.size() > 2000) throw std::runtime_error("At most 2000 poster tiles can be selected");
  for (const auto& tile : tiles) {
    const double value = tile.toDouble();
    if (!tile.isDouble() || !std::isfinite(value) || value < 1 || value > 2000 || value != std::floor(value))
      throw std::runtime_error("Poster tile numbers must be whole numbers from 1 to 2000");
    settings.poster_tiles.push_back(static_cast<unsigned>(value));
  }
  const auto binding = keyword(p, "binding", "left");
  if (binding != "left" && binding != "right") throw std::runtime_error("Unknown booklet binding");
  settings.right_binding = binding == "right";
  settings.signature_pages = integer("signature_pages", 16, 64);
  if (settings.signature_pages < 4 || settings.signature_pages % 4)
    throw std::runtime_error("Booklet signatures must contain 4 to 64 pages in multiples of four");
  if (settings.booklet) {
    settings.rows = 1;
    settings.columns = 2;
    settings.auto_rotate = false;
  }
  if (settings.paired_cards) settings.auto_rotate = false;
  if (settings.poster) {
    settings.rows = settings.columns = 1;
    settings.auto_rotate = false;
  }
  settings.creep = numeric(p, "creep_mm", 0) * mm;
  if (settings.creep < 0 || settings.creep > 25 * mm)
    throw std::runtime_error("Booklet creep must be between zero and 25 mm");
  settings.gap_x = numeric(p, "gap_x_mm", 0) * mm;
  settings.gap_y = numeric(p, "gap_y_mm", 0) * mm;
  settings.margin = numeric(p, "margin_mm", 0) * mm;
  settings.offset_x = numeric(p, "offset_x_mm", 0) * mm;
  settings.offset_y = numeric(p, "offset_y_mm", 0) * mm;
  settings.bleed = numeric(p, "bleed_mm", 0) * mm;
  settings.trim_marks = flag(p, "trim_marks", false);
  settings.mark_offset = numeric(p, "mark_offset_mm", 2) * mm;
  settings.mark_length = numeric(p, "mark_length_mm", 3) * mm;
  settings.mark_width = numeric(p, "mark_width_pt", .25);
  return settings;
}

QJsonObject portable_print_settings(const application::PrintSettings& s) {
  const auto scaling = s.scaling == application::PrintScale::actual ? "actual" :
      s.scaling == application::PrintScale::fit ? "fit" :
      s.scaling == application::PrintScale::custom ? "custom" : "shrink";
  return {{"destination", "pdf"}, {"media", "custom"},
      {"paper_width_mm", s.media.width / mm}, {"paper_height_mm", s.media.height / mm},
      {"landscape", s.landscape}, {"scaling", scaling}, {"percent", s.percent},
      {"copies", int(s.copies)}, {"collate", s.collate}, {"reverse_order", s.reverse_order},
      {"sides", QString::fromLatin1(application::print_sides_name(s.sides).data())},
      {"auto_rotate", s.auto_rotate}, {"rows", int(s.rows)}, {"columns", int(s.columns)},
      {"layout", s.booklet ? "booklet" : s.paired_cards ? "paired_cards" : s.poster ? "poster" : "grid"},
      {"poster_overlap_mm", s.poster_overlap / mm}, {"binding", s.right_binding ? "right" : "left"},
      {"signature_pages", int(s.signature_pages)}, {"creep_mm", s.creep / mm},
      {"gap_x_mm", s.gap_x / mm}, {"gap_y_mm", s.gap_y / mm}, {"margin_mm", s.margin / mm},
      {"offset_x_mm", s.offset_x / mm}, {"offset_y_mm", s.offset_y / mm},
      {"bleed_mm", s.bleed / mm}, {"trim_marks", s.trim_marks},
      {"mark_offset_mm", s.mark_offset / mm}, {"mark_length_mm", s.mark_length / mm},
      {"mark_width_pt", s.mark_width}};
}

QJsonObject validate_print_preset(const QJsonObject& p) {
  const auto allowed = portable_print_settings({});
  for (auto it = p.begin(); it != p.end(); ++it)
    if (!allowed.contains(it.key()))
      throw std::runtime_error(("Unsupported portable print setting: " + it.key()).toStdString());
  if (keyword(p, "destination", "pdf") != "pdf" || keyword(p, "media", "custom") != "custom")
    throw std::runtime_error("Portable print presets use PDF with explicit physical paper dimensions");
  auto settings = read_print_settings(p);
  struct Range { const char* name; double low, high; };
  // Portable layouts must round-trip through the production controls without
  // silently clamping an imported value. Direct job planning has its own budget.
  constexpr Range ranges[]{{"gap_x_mm", 0, 100}, {"gap_y_mm", 0, 100}, {"margin_mm", 0, 100},
      {"offset_x_mm", -100, 100}, {"offset_y_mm", -100, 100}, {"bleed_mm", 0, 25},
      {"mark_offset_mm", 0, 25}, {"mark_length_mm", .1, 25}, {"mark_width_pt", .1, 2}};
  const auto resolved = portable_print_settings(settings);
  for (const auto& range : ranges) {
    const auto value = resolved.value(range.name).toDouble();
    if (value < range.low || value > range.high)
      throw std::runtime_error(std::string("Portable preset control is outside its supported range: ") + range.name);
  }
  const auto width = numeric(p, "paper_width_mm", 210);
  const auto height = numeric(p, "paper_height_mm", 297);
  if (width < 10 || height < 10 || width > 5000 || height > 5000)
    throw std::runtime_error("Preset paper edges must be between 10 and 5000 mm");
  settings.media = {"custom", width * mm, height * mm};
  const std::array<application::PrintPage, 2> pages{{{"front", 72, 72}, {"back", 72, 72}}};
  (void)application::plan_print(std::span(pages).first(settings.paired_cards ? 2 : 1), settings);
  return portable_print_settings(settings);
}
}  // namespace vecto_desktop
