#include "vecto/application/color_sets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <sstream>

namespace vecto::application {

namespace {

constexpr std::string_view kHeader = "vecto-color-sets 1";

std::string number_text(double value) {
  char buffer[32];
  const auto written = std::snprintf(buffer, sizeof(buffer), "%.17g", value);
  return std::string(buffer, static_cast<std::size_t>(std::max(0, written)));
}

std::string uuid_text(const core::Uuid& id) {
  return id.empty() ? std::string{"-"} : id.text();
}

core::Uuid uuid_of(const std::string& text) {
  return text == "-" ? core::Uuid{} : core::Uuid(text);
}

// One color per line: red green blue alpha space black ink swatch.
std::string color_line(const ColorSetColor& entry) {
  const auto& c = entry.color;
  return number_text(c.red) + ' ' + number_text(c.green) + ' ' + number_text(c.blue) + ' ' +
         number_text(c.alpha) + ' ' + std::to_string(static_cast<int>(c.space)) + ' ' +
         number_text(c.black) + ' ' + uuid_text(c.ink) + ' ' + uuid_text(entry.swatch);
}

std::optional<ColorSetColor> parse_color(std::istringstream& in) {
  ColorSetColor entry;
  int space = 0;
  std::string ink, swatch;
  if (!(in >> entry.color.red >> entry.color.green >> entry.color.blue >> entry.color.alpha >> space >>
        entry.color.black >> ink >> swatch))
    return std::nullopt;
  for (const double value : {entry.color.red, entry.color.green, entry.color.blue, entry.color.alpha, entry.color.black})
    if (!std::isfinite(value)) return std::nullopt;
  if (space < 0 || space > static_cast<int>(core::ColorSpace::ink)) return std::nullopt;
  entry.color.space = static_cast<core::ColorSpace>(space);
  entry.color.ink = uuid_of(ink);
  entry.swatch = uuid_of(swatch);
  return entry;
}

}  // namespace

ColorSetColor ColorSets::ink() const {
  if (loose_active()) return loose_;
  const auto& set = sets_[*current_];
  return set.colors[set.active];
}

std::optional<std::size_t> ColorSets::find(std::size_t set, const ColorSetColor& color) const {
  if (set >= sets_.size()) return std::nullopt;
  const auto& colors = sets_[set].colors;
  // Colors match by value; the swatch link is carried along, not compared.
  const auto found = std::ranges::find(colors, color.color, &ColorSetColor::color);
  if (found == colors.end()) return std::nullopt;
  return static_cast<std::size_t>(std::distance(colors.begin(), found));
}

bool ColorSets::ink_changed(const ColorSetColor& ink) {
  if (ink == this->ink()) return false;
  if (current_) {
    if (const auto index = find(*current_, ink)) {
      auto& set = sets_[*current_];
      set.active = *index;
      set.colors[*index].swatch = ink.swatch;
      loose_active_ = false;
      return true;
    }
  }
  loose_ = ink;
  loose_active_ = true;
  return true;
}

bool ColorSets::edit_active(const ColorSetColor& color) {
  if (loose_active()) {
    if (loose_ == color) return false;
    loose_ = color;
    return true;
  }
  auto& set = sets_[*current_];
  if (const auto existing = find(*current_, color); existing && *existing != set.active) return false;
  if (set.colors[set.active] == color) return false;
  set.colors[set.active] = color;
  return true;
}

ColorSets::Toggle ColorSets::start_set(std::vector<ColorSetColor> colors) {
  // Duplicates collapse: a set never holds the same color twice.
  std::vector<ColorSetColor> unique;
  for (auto& color : colors)
    if (std::ranges::find(unique, color.color, &ColorSetColor::color) == unique.end()) unique.push_back(std::move(color));
  sets_.insert(sets_.begin(), ColorSet{std::move(unique), 0});
  sets_.front().active = sets_.front().colors.size() - 1;
  if (sets_.size() > kColorSetMaximumSets) sets_.pop_back();
  current_ = 0;
  loose_active_ = false;
  return Toggle::started;
}

bool ColorSets::insert(std::size_t set, std::size_t index, const ColorSetColor& color) {
  auto& colors = sets_[set].colors;
  if (colors.size() >= kColorSetMaximumColors) return false;
  index = std::min(index, colors.size());
  colors.insert(colors.begin() + static_cast<std::ptrdiff_t>(index), color);
  // The active color keeps its identity when a color lands before it.
  if (colors.size() > 1 && index <= sets_[set].active) ++sets_[set].active;
  return true;
}

ColorSets::Toggle ColorSets::toggle(const ColorSetColor& color) {
  if (current_) {
    if (const auto index = find(*current_, color)) {
      (void)remove(*current_, *index);
      return Toggle::removed;
    }
  }
  if (loose_active()) return start_set({loose_, color});
  auto& set = sets_[*current_];
  const std::size_t position = set.active + 1;
  if (!insert(*current_, position, color)) return Toggle::full;
  set.active = position;
  return Toggle::added;
}

ColorSets::Toggle ColorSets::add_variant(const ColorSetColor& original, const ColorSetColor& variant) {
  if (loose_active()) {
    loose_ = original;
    return start_set({original, variant});
  }
  auto& set = sets_[*current_];
  set.colors[set.active] = original;
  if (const auto existing = find(*current_, variant)) {
    set.active = *existing;
    return Toggle::added;
  }
  const std::size_t position = set.active + 1;
  if (!insert(*current_, position, variant)) return Toggle::full;
  set.active = position;
  return Toggle::added;
}

ColorSets::Toggle ColorSets::add_loose() {
  if (!current_) return start_set({loose_});
  if (const auto existing = find(*current_, loose_)) {
    sets_[*current_].active = *existing;
    loose_active_ = false;
    return Toggle::added;
  }
  auto& set = sets_[*current_];
  if (!insert(*current_, set.colors.size(), loose_)) return Toggle::full;
  set.active = set.colors.size() - 1;
  loose_active_ = false;
  return Toggle::added;
}

bool ColorSets::cycle(int step) {
  if (!current_) return false;
  auto& set = sets_[*current_];
  if (loose_active_) {
    loose_active_ = false;
    return true;
  }
  const auto count = static_cast<long>(set.colors.size());
  set.active = static_cast<std::size_t>(((static_cast<long>(set.active) + step) % count + count) % count);
  return true;
}

bool ColorSets::activate(std::size_t set, std::size_t index) {
  if (set >= sets_.size() || index >= sets_[set].colors.size()) return false;
  current_ = set;
  sets_[set].active = index;
  loose_active_ = false;
  return true;
}

void ColorSets::activate_loose() { loose_active_ = true; }

bool ColorSets::remove(std::size_t set, std::size_t index) {
  if (set >= sets_.size() || index >= sets_[set].colors.size()) return false;
  auto& entry = sets_[set];
  const bool was_ink = !loose_active() && current_ == set && entry.active == index;
  const auto removed = entry.colors[index];
  entry.colors.erase(entry.colors.begin() + static_cast<std::ptrdiff_t>(index));
  if (entry.colors.empty()) {
    // Removing the last color keeps it as the brush ink, now the loose color.
    if (was_ink) loose_ = removed;
    return remove_set(set);
  }
  // Removing the active color selects the one before it, which an accidental add
  // followed (adds land after the active color).
  if (entry.active > index || (entry.active == index && entry.active > 0)) --entry.active;
  return true;
}

bool ColorSets::remove_set(std::size_t set) {
  if (set >= sets_.size()) return false;
  // The brush keeps its color: the deleted set's color in use becomes the loose color.
  if (!loose_active() && current_ == set && !sets_[set].colors.empty()) loose_ = ink();
  sets_.erase(sets_.begin() + static_cast<std::ptrdiff_t>(set));
  if (sets_.empty()) {
    current_.reset();
    loose_active_ = true;
    return true;
  }
  if (current_ == set) {
    // The neighbouring set becomes current; the brush keeps painting with the loose color.
    current_ = std::min(set, sets_.size() - 1);
    loose_active_ = true;
  } else if (current_ && *current_ > set) {
    --*current_;
  }
  return true;
}

bool ColorSets::move(std::size_t set, std::size_t from, std::size_t to) {
  if (set >= sets_.size() || from >= sets_[set].colors.size()) return false;
  auto& entry = sets_[set];
  to = std::min(to, entry.colors.size());
  if (to == from || to == from + 1) return false;
  const bool active = entry.active == from;
  const auto color = entry.colors[from];
  const auto active_color = entry.colors[entry.active];
  entry.colors.erase(entry.colors.begin() + static_cast<std::ptrdiff_t>(from));
  if (to > from) --to;
  entry.colors.insert(entry.colors.begin() + static_cast<std::ptrdiff_t>(to), color);
  entry.active = active ? to : *find(set, active_color);
  return true;
}

bool ColorSets::replace_with_loose(std::size_t set, std::size_t index) {
  if (set >= sets_.size() || index >= sets_[set].colors.size()) return false;
  if (const auto existing = find(set, loose_); existing && *existing != index) return false;
  sets_[set].colors[index] = loose_;
  return activate(set, index);
}

bool ColorSets::insert_loose(std::size_t set, std::size_t index) {
  if (set >= sets_.size() || find(set, loose_)) return false;
  index = std::min(index, sets_[set].colors.size());
  if (!insert(set, index, loose_)) return false;
  return activate(set, index);
}

std::string ColorSets::serialize() const {
  std::string out{kHeader};
  out += "\nloose " + color_line(loose_) + "\n";
  out += "state " + std::to_string(current_ ? static_cast<long>(*current_) : -1L) + ' ' + (loose_active_ ? "1" : "0") + "\n";
  for (const auto& set : sets_) {
    out += "set " + std::to_string(set.active) + ' ' + std::to_string(set.colors.size()) + "\n";
    for (const auto& color : set.colors) out += "color " + color_line(color) + "\n";
  }
  return out;
}

ColorSets ColorSets::parse(std::string_view text) {
  ColorSets result;
  std::istringstream lines{std::string(text)};
  std::string line;
  if (!std::getline(lines, line) || line != kHeader) return {};
  long current = -1;
  int loose_active = 1;
  while (std::getline(lines, line)) {
    std::istringstream in(line);
    std::string kind;
    in >> kind;
    if (kind == "loose") {
      const auto color = parse_color(in);
      if (!color) return {};
      result.loose_ = *color;
    } else if (kind == "state") {
      if (!(in >> current >> loose_active)) return {};
    } else if (kind == "set") {
      std::size_t active = 0, count = 0;
      if (!(in >> active >> count) || count == 0 || count > kColorSetMaximumColors) return {};
      if (result.sets_.size() >= kColorSetMaximumSets) return {};
      ColorSet set;
      set.active = active;
      for (std::size_t index = 0; index < count; ++index) {
        if (!std::getline(lines, line)) return {};
        std::istringstream color_in(line);
        color_in >> kind;
        const auto color = kind == "color" ? parse_color(color_in) : std::nullopt;
        if (!color || std::ranges::find(set.colors, color->color, &ColorSetColor::color) != set.colors.end()) return {};
        set.colors.push_back(*color);
      }
      if (set.active >= set.colors.size()) return {};
      result.sets_.push_back(std::move(set));
    } else if (!kind.empty()) {
      return {};
    }
  }
  if (current >= static_cast<long>(result.sets_.size()) || current < -1) return {};
  if (current >= 0) result.current_ = static_cast<std::size_t>(current);
  result.loose_active_ = loose_active != 0 || !result.current_;
  return result;
}

}  // namespace vecto::application
