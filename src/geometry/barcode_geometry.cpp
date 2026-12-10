#include "barcode_geometry.hpp"
#include "vecto/core/barcode_options.hpp"
#include "barcode_runtime.hpp"
#include "vecto/text/text_bridge.h"

#include <zint.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <numbers>
#include <optional>
#include <stdexcept>

namespace vecto::core {
namespace {

void rectangle(CanonicalPath& path, double x, double y, double width, double height) {
  path.elements.push_back({PathVerb::move, {{{x, y}}}});
  path.elements.push_back({PathVerb::line, {{{x + width, y}}}});
  path.elements.push_back({PathVerb::line, {{{x + width, y + height}}}});
  path.elements.push_back({PathVerb::line, {{{x, y + height}}}});
  path.elements.push_back({PathVerb::close, {}});
}

void circle(CanonicalPath& path, double x, double y, double radius, bool reverse = false) {
  constexpr double k = 0.5522847498307936;
  const double direction = reverse ? -1.0 : 1.0;
  path.elements.push_back({PathVerb::move, {{{x + radius, y}}}});
  for (int quadrant = 0; quadrant < 4; ++quadrant) {
    const double angle = direction * quadrant * std::numbers::pi / 2;
    const double next = angle + direction * std::numbers::pi / 2;
    const Point start{x + radius * std::cos(angle), y + radius * std::sin(angle)};
    const Point end{x + radius * std::cos(next), y + radius * std::sin(next)};
    path.elements.push_back({PathVerb::cubic, {{
        {start.x - direction * k * radius * std::sin(angle), start.y + direction * k * radius * std::cos(angle)},
        {end.x + direction * k * radius * std::sin(next), end.y - direction * k * radius * std::cos(next)}, end}}});
  }
  path.elements.push_back({PathVerb::close, {}});
}

void text_outline(CanonicalPath& path, const zint_vector_string& text, bool bold) {
  VectoTextShapeInput input{};
  input.abi_version = VECTO_TEXT_ABI_VERSION;
  input.utf8 = text.text;
  input.utf8_length = static_cast<std::size_t>(text.length);
  // The pinned font bundled with the text bridge keeps outlines identical on
  // every machine, unlike a system "sans-serif" lookup.
  constexpr std::string_view family = "Noto Sans";
  input.family_utf8 = reinterpret_cast<const std::uint8_t*>(family.data());
  input.family_length = family.size();
  const std::string_view style = bold ? "Bold" : "Regular";
  input.style_utf8 = reinterpret_cast<const std::uint8_t*>(style.data());
  input.style_length = style.size();
  input.size = text.fsize;
  input.weight = bold ? 700.0f : 400.0f;
  input.stretch = 100;
  input.leading = 1.2f;
  // A zero typography extension requests the text bridge's complete defaults.
  VectoTextShapeResult shaped{};
  struct Owner final {
    VectoTextShapeResult& value;
    ~Owner() { vecto_text_shape_result_free(&value); }
  } owner{shaped};
  if (vecto_text_shape(&input, &shaped) || shaped.status) {
    const auto detail = shaped.error_utf8
        ? std::string(reinterpret_cast<const char*>(shaped.error_utf8), shaped.error_length)
        : std::string("text shaping failed");
    throw std::runtime_error("Barcode readable text could not be outlined: " + detail);
  }
  const double advance = shaped.line_count ? shaped.lines[0].width : shaped.max_x - shaped.min_x;
  const double baseline = shaped.line_count ? shaped.lines[0].baseline : 0.0;
  // Zint places text for its own font metrics, e.g. EAN/UPC digit groups
  // between guard bars. Narrow wider outlines to its width so they never overlap bars.
  const double fit = text.width > 0 && advance > text.width ? text.width / advance : 1.0;
  const double fitted = advance * fit;
  const double x = text.x - (text.halign == 0 ? fitted / 2 : text.halign == 2 ? fitted : 0.0);
  const double y = text.y - baseline;
  for (std::size_t i = 0; i < shaped.command_count; ++i) {
    const auto& command = shaped.commands[i];
    const auto verb = command.verb == VECTO_TEXT_PATH_MOVE ? PathVerb::move
        : command.verb == VECTO_TEXT_PATH_LINE ? PathVerb::line
        : command.verb == VECTO_TEXT_PATH_CUBIC ? PathVerb::cubic : PathVerb::close;
    path.elements.push_back({verb, {{{x + command.x1 * fit, y + command.y1},
        {x + command.x2 * fit, y + command.y2}, {x + command.x3 * fit, y + command.y3}}}});
  }
}

std::size_t element_cost(const BarcodeGeometry& geometry) {
  std::size_t cost = geometry.path ? geometry.path->elements.size() : 0;
  for (const auto& member : geometry.members) {
    if (member.path && member.path != geometry.path) {
      cost += member.path->elements.size();
    }
  }
  return cost + 1;
}

}  // namespace

BarcodeGeometry make_barcode_geometry(const BarcodeIntent& intent, BarcodeRuntime& runtime) {
  // Encode the authored height first. The height range costs dozens of
  // encode-only probes, so it is measured only when the encoder rejects the height.
  std::optional<BarcodeRuntime::Symbol> symbol;
  symbol.emplace(runtime, intent);
  if (intent.height != 0 && barcode_height_rejected(symbol->diagnostic())) {
    const auto range = runtime.height_range(intent);
    if (range.resolved) {
      auto constrained = intent;
      constrained.height = std::clamp(constrained.height, range.minimum, range.maximum);
      symbol.reset();
      symbol.emplace(runtime, constrained);
    }
  }
  BarcodeGeometry result;
  result.diagnostic = symbol->diagnostic();
  result.path = std::make_shared<const CanonicalPath>();
  if (symbol->failed() || !symbol->get().vector) {
    return result;
  }
  const auto& vector = *symbol->get().vector;
  std::map<int, CanonicalPath> paths;
  for (auto* rect = vector.rectangles; rect; rect = rect->next) {
    rectangle(paths[rect->colour], rect->x, rect->y, rect->width, rect->height);
  }
  for (auto* hex = vector.hexagons; hex; hex = hex->next) {
    auto& path = paths[-1];
    const double radius = hex->diameter / std::sqrt(3.0);
    for (int corner = 0; corner < 6; ++corner) {
      const double angle = (hex->rotation - 90.0 + corner * 60.0) * std::numbers::pi / 180.0;
      path.elements.push_back({corner ? PathVerb::line : PathVerb::move,
          {{{hex->x + radius * std::cos(angle), hex->y + radius * std::sin(angle)}}}});
    }
    path.elements.push_back({PathVerb::close, {}});
  }
  for (auto* dot = vector.circles; dot; dot = dot->next) {
    auto& path = paths[-1];
    circle(path, dot->x, dot->y, (dot->diameter + dot->width) / 2.0);
    if (dot->width > 0 && dot->diameter > dot->width) {
      circle(path, dot->x, dot->y, (dot->diameter - dot->width) / 2.0, true);
    }
  }
  for (auto* text = vector.strings; text; text = text->next) {
    text_outline(paths[-1], *text, intent.bold_text);
  }
  const double scale = intent.module_size;
  const auto member_count = static_cast<std::uint32_t>(paths.size() + (intent.background_enabled ? 1 : 0));
  CanonicalPath merged;
  merged.bounds = {-vector.width * scale / 2, -vector.height * scale / 2,
      vector.width * scale, vector.height * scale};
  if (intent.background_enabled) {
    CanonicalPath background;
    background.bounds = merged.bounds;
    rectangle(background, background.bounds.x, background.bounds.y,
        background.bounds.width, background.bounds.height);
    result.members.push_back({std::make_shared<const CanonicalPath>(std::move(background)), 0, member_count, 0});
  }
  std::vector<std::pair<int, CanonicalPath>> foreground;
  for (auto& [color, path] : paths) {
    for (auto& element : path.elements) {
      for (auto& point : element.points) {
        point.x = (point.x - vector.width / 2.0) * scale;
        point.y = (point.y - vector.height / 2.0) * scale;
      }
    }
    path.bounds = merged.bounds;
    merged.elements.insert(merged.elements.end(), path.elements.begin(), path.elements.end());
    foreground.emplace_back(color, std::move(path));
  }
  result.path = std::make_shared<const CanonicalPath>(std::move(merged));
  for (auto& [color, path] : foreground) {
    if (!intent.background_enabled && foreground.size() == 1 && color == -1) {
      break;
    }
    // A single foreground member draws exactly the merged path, so it shares it.
    auto shared = foreground.size() == 1 ? result.path
        : std::make_shared<const CanonicalPath>(std::move(path));
    result.members.push_back({std::move(shared), static_cast<std::uint32_t>(result.members.size()),
        member_count, color});
  }
  return result;
}

std::shared_ptr<const BarcodeGeometry> barcode_geometry(const BarcodeIntent& intent, BarcodeRuntime* runtime) {
  struct Entry final {
    BarcodeIntent key;
    std::shared_ptr<const BarcodeGeometry> value;
    std::size_t cost{};
  };
  static std::mutex mutex;
  static std::vector<Entry> entries;
  static std::size_t total = 0;
  // About 56 MB of path elements at most; a large Aztec or PDF417 symbol is
  // tens of thousands of elements, so ordinary documents never evict.
  constexpr std::size_t budget = 1'000'000;
  constexpr std::size_t capacity = 64;
  auto key = intent;
  // Background colour is applied when members are drawn, not baked into paths.
  key.background = {};
  {
    const std::lock_guard lock(mutex);
    const auto found = std::ranges::find_if(entries, [&](const Entry& entry) {
      return entry.key == key;
    });
    if (found != entries.end()) {
      std::rotate(found, found + 1, entries.end());
      return entries.back().value;
    }
  }
  std::shared_ptr<BarcodeRuntime> lease;
  if (!runtime) {
    lease = BarcodeRuntime::acquire();
    runtime = lease.get();
  }
  auto value = std::make_shared<const BarcodeGeometry>(make_barcode_geometry(intent, *runtime));
  const auto cost = element_cost(*value);
  if (cost > budget) {
    return value;
  }
  const std::lock_guard lock(mutex);
  const auto found = std::ranges::find_if(entries, [&](const Entry& entry) {
    return entry.key == key;
  });
  if (found != entries.end()) {
    return found->value;
  }
  while (!entries.empty() && (total + cost > budget || entries.size() == capacity)) {
    total -= entries.front().cost;
    entries.erase(entries.begin());
  }
  entries.push_back({std::move(key), value, cost});
  total += cost;
  return value;
}

CanonicalPath make_barcode_path(const BarcodeIntent& intent) {
  try {
    return *barcode_geometry(intent)->path;
  } catch (const std::exception&) {
    // Bounds and document queries must remain usable if the runtime is missing.
    // The evaluator reports the failure through its ordinary warning surface.
    return {};
  }
}

Rect barcode_bounds(const BarcodeIntent& intent) {
  try {
    return barcode_geometry(intent)->path->bounds;
  } catch (const std::exception&) {
    return {};
  }
}

std::string barcode_diagnostic(const BarcodeIntent& intent) noexcept {
  try {
    return barcode_geometry(intent)->diagnostic;
  } catch (const std::exception& error) {
    try {
      return error.what();
    } catch (...) {
      return {};
    }
  }
}

}  // namespace vecto::core
