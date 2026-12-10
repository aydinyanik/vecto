#include "vecto/core/graph_node_handles.hpp"

#include "vecto/core/document_properties.hpp"
#include "vecto/core/node_graph_modifiers.hpp"
#include "vecto/core/noise.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {

using K = PropertyGraphNodeKind;
using Kind = GraphHandleKind;
using Space = GraphHandleSpace;

// Create Grid: the grid's size, centred on the node's origin.
constexpr std::array kGridHandles{
    GraphHandleDescriptor{.kind = Kind::rectangle, .fields = {kPrimitiveWidth, kPrimitiveHeight}},
};

// Cloner: the clones' Position offset, the grid step and the radial radius.
constexpr std::array kClonerHandles{
    GraphHandleDescriptor{.kind = Kind::point, .fields = {kClonerPositionX, kClonerPositionY}},
    GraphHandleDescriptor{.kind = Kind::line, .fields = {kClonerGridSpacingX, kClonerGridSpacingY},
                          .when_field = kClonerDistribution, .when_choice = "grid"},
    GraphHandleDescriptor{.kind = Kind::radius, .fields = {kClonerRadialRadius, {}},
                          .when_field = kClonerDistribution, .when_choice = "radial"},
};

// Noise: the lattice Offset, and Frequency as the size of one lattice cell.
constexpr std::array kNoiseHandles{
    GraphHandleDescriptor{.kind = Kind::point, .space = Space::noise_domain,
                          .fields = {"noise.offset_x", "noise.offset_y"}},
    GraphHandleDescriptor{.kind = Kind::radius, .space = Space::noise_domain, .fields = {"noise.frequency", {}}},
};

constexpr double kMinimumExtent = 1e-6;

std::optional<double> number(const GraphHandleValues& values, std::string_view field) {
  const auto value = values(field);
  if (!value) return std::nullopt;
  if (const auto* real = std::get_if<double>(&*value)) return *real;
  if (const auto* integer = std::get_if<std::int64_t>(&*value)) return static_cast<double>(*integer);
  return std::nullopt;
}

// An enumeration holds `choice`: by name, or by its index in the native choice list.
bool holds_choice(const PropertyGraphNode& settings, const GraphHandleValues& values,
                  std::string_view field, std::string_view choice) {
  const auto value = values(field);
  if (!value) return false;
  if (const auto* text = std::get_if<std::string>(&*value)) return *text == choice;
  const auto* index = std::get_if<std::int64_t>(&*value);
  const auto type = graph_native_type(settings);
  if (!index || !type) return false;
  const auto spec = std::ranges::find(type->properties, field, &NativeGraphProperty::id);
  if (spec == type->properties.end()) return false;
  std::string_view choices = spec->choices;
  for (std::int64_t at = 0; !choices.empty(); ++at) {
    const auto end = choices.find('|');
    if (at == *index) return choices.substr(0, end) == choice;
    if (end == std::string_view::npos) break;
    choices.remove_prefix(end + 1);
  }
  return false;
}

double clamped(const PropertyGraphNode& settings, std::string_view field, double value) {
  if (settings.kind == K::noise) {
    if (field == "noise.frequency") return std::clamp(value, .01, kScalarNoiseMaxFrequency);
    return std::clamp(value, -1000000., 1000000.);
  }
  if (const auto type = graph_native_type(settings)) {
    const auto spec = std::ranges::find(type->properties, field, &NativeGraphProperty::id);
    if (spec != type->properties.end() && spec->maximum > spec->minimum)
      return std::clamp(value, spec->minimum, spec->maximum);
  }
  return value;
}

// A Noise node's lattice size per cell axis: its domain divided by its frequency. Wired domain
// inputs are unknown here.
std::optional<Point> noise_cell(const PropertyGraphNode& settings, const PropertyGraphNode& wiring,
                                const GraphHandleValues& values) {
  const auto frequency = number(values, "noise.frequency");
  if (!frequency || *frequency <= 0 || graph_input(wiring, 2) || graph_input(wiring, 3)) return std::nullopt;
  const double width = settings.input_values[2], height = settings.input_values[3];
  if (!(width > 0) || !(height > 0)) return std::nullopt;
  return Point{width / *frequency, height / *frequency};
}

// The origin of `space` in owner-local coordinates.
std::optional<Point> space_origin(const PropertyGraphNode& settings, const PropertyGraphNode& wiring, Space space,
                                  const GraphHandleValues& values, const GraphHandleContext& context) {
  if (space == Space::local) return Point{};
  if (space == Space::noise_domain) {
    if (!noise_cell(settings, wiring, values)) return std::nullopt;
    return Point{};
  }
  const auto x = number(values, kGraphTransformPivotX), y = number(values, kGraphTransformPivotY);
  if (!x || !y) return std::nullopt;
  if (holds_choice(settings, values, kGraphTransformPivotMode, "fixed")) return Point{*x, *y};
  if (!context.input_bounds) return std::nullopt;
  const auto& box = *context.input_bounds;
  return Point{box.x + box.width * .5 + *x, box.y + box.height * .5 + *y};
}

double wrapped_degrees(double degrees) {
  degrees = std::fmod(degrees + 180., 360.);
  if (degrees < 0) degrees += 360.;
  return degrees - 180.;
}

}  // namespace

std::span<const GraphHandleDescriptor> graph_node_handle_descriptors(const PropertyGraphNode& node) noexcept {
  if (node.kind == K::primitive && node.native_type == "grid") return kGridHandles;
  if (node.kind == K::cloner) return kClonerHandles;
  if (node.kind == K::noise) return kNoiseHandles;
  return {};
}

std::vector<GraphNodeHandle> graph_node_handles(const PropertyGraphNode& settings, const PropertyGraphNode& wiring,
                                                const GraphHandleValues& values, const GraphHandleContext& context) {
  const auto descriptors = graph_node_handle_descriptors(settings);
  std::vector<GraphNodeHandle> handles;
  // Placed handles by descriptor, for the descriptors centred on another one.
  std::vector<std::optional<Point>> placed(descriptors.size());
  for (std::size_t index = 0; index < descriptors.size(); ++index) {
    const auto& descriptor = descriptors[index];
    if (!descriptor.when_field.empty() &&
        !holds_choice(settings, values, descriptor.when_field, descriptor.when_choice)) continue;
    const auto origin = space_origin(settings, wiring, descriptor.space, values, context);
    if (!origin) continue;
    std::optional<Point> center = *origin;
    if (descriptor.center) center = *descriptor.center < placed.size() ? placed[*descriptor.center] : std::nullopt;
    if (!center) continue;
    GraphNodeHandle handle{static_cast<std::uint8_t>(index), descriptor.kind, {}, *center, {}};
    bool readable = true;
    for (const auto field : descriptor.fields) {
      if (field.empty()) continue;
      if (graph_node_handle_field_wired(wiring, field) || !number(values, field)) readable = false;
      handle.fields.push_back(field);
    }
    if (!readable || handle.fields.empty()) continue;
    const double a = *number(values, handle.fields[0]);
    const double b = handle.fields.size() > 1 ? *number(values, handle.fields[1]) : 0.;
    if (descriptor.space == Space::noise_domain) {
      const auto cell = *noise_cell(settings, wiring, values);
      // The lattice origin lies at offset cells; one cell from the space origin is the scale.
      if (descriptor.kind == Kind::point) handle.position = {a * cell.x, b * cell.y};
      else handle.position = {center->x + cell.x, center->y};
    } else {
      switch (descriptor.kind) {
        case Kind::point: case Kind::line:
          handle.position = {center->x + a, center->y + b};
          break;
        case Kind::radius:
          handle.position = {center->x + a, center->y};
          break;
        case Kind::angle: {
          const double radians = a * std::numbers::pi / 180.;
          handle.position = {center->x + context.angle_reach * std::cos(radians),
                             center->y + context.angle_reach * std::sin(radians)};
          break;
        }
        case Kind::rectangle:
          handle.position = {center->x + a * .5, center->y + b * .5};
          break;
      }
    }
    placed[index] = handle.position;
    handles.push_back(std::move(handle));
  }
  return handles;
}

std::vector<std::pair<std::string_view, double>> graph_node_handle_edit(
    const PropertyGraphNode& settings, const GraphNodeHandle& handle, Point point,
    const GraphHandleValues& values, const GraphHandleContext&) {
  std::vector<std::pair<std::string_view, double>> edits;
  const auto descriptors = graph_node_handle_descriptors(settings);
  if (handle.descriptor >= descriptors.size() || handle.fields.empty()) return edits;
  const auto& descriptor = descriptors[handle.descriptor];
  const auto set = [&](std::string_view field, double value) {
    if (std::isfinite(value)) edits.emplace_back(field, clamped(settings, field, value));
  };
  const double dx = point.x - handle.center.x, dy = point.y - handle.center.y;
  if (descriptor.space == Space::noise_domain) {
    const auto frequency = number(values, "noise.frequency");
    if (!frequency || *frequency <= 0) return edits;
    const double width = settings.input_values[2], height = settings.input_values[3];
    if (descriptor.kind == Kind::point && handle.fields.size() == 2) {
      set(handle.fields[0], point.x * *frequency / width);
      set(handle.fields[1], point.y * *frequency / height);
    } else if (descriptor.kind == Kind::radius) {
      set(handle.fields[0], width / std::max(kMinimumExtent, std::hypot(dx, dy)));
    }
    return edits;
  }
  switch (descriptor.kind) {
    case Kind::point: case Kind::line:
      if (handle.fields.size() == 2) {
        set(handle.fields[0], dx);
        set(handle.fields[1], dy);
      }
      break;
    case Kind::radius:
      set(handle.fields[0], std::hypot(dx, dy));
      break;
    case Kind::angle: {
      const auto current = number(values, handle.fields[0]);
      if (!current || std::hypot(dx, dy) < kMinimumExtent) break;
      const double pointer = std::atan2(dy, dx) * 180. / std::numbers::pi;
      set(handle.fields[0], *current + wrapped_degrees(pointer - *current));
      break;
    }
    case Kind::rectangle:
      if (handle.fields.size() == 2) {
        set(handle.fields[0], std::max(kMinimumExtent, 2. * std::abs(dx)));
        set(handle.fields[1], std::max(kMinimumExtent, 2. * std::abs(dy)));
      }
      break;
  }
  return edits;
}

bool graph_node_handle_field_wired(const PropertyGraphNode& wiring, std::string_view field) {
  if (wiring.kind == K::noise) {
    constexpr std::string_view prefix = "noise.";
    if (!field.starts_with(prefix)) return true;
    const auto port = graph_noise_input_port(field.substr(prefix.size()));
    return port >= kGraphNoiseInputCount || graph_input(wiring, port).has_value();
  }
  return graph_input(wiring, graph_property_port(wiring, field)).has_value();
}

std::optional<double> graph_node_handle_default(const PropertyGraphNode& settings, std::string_view field) {
  if (settings.kind == K::noise) {
    const ScalarNoiseSettings noise;
    if (field == "noise.offset_x") return noise.offset_x;
    if (field == "noise.offset_y") return noise.offset_y;
    if (field == "noise.frequency") return noise.frequency;
    return std::nullopt;
  }
  const auto type = graph_native_type(settings);
  if (!type) return std::nullopt;
  const auto spec = std::ranges::find(type->properties, field, &NativeGraphProperty::id);
  if (spec == type->properties.end()) return std::nullopt;
  if (const auto* real = std::get_if<double>(&spec->initial)) return *real;
  if (const auto* integer = std::get_if<std::int64_t>(&spec->initial)) return static_cast<double>(*integer);
  return std::nullopt;
}

bool graph_transform_node(const PropertyGraphNode& node) noexcept {
  return node.kind == K::modifier && node.native_type == kGraphTransform;
}

std::optional<Point> graph_transform_pivot_origin(const PropertyGraphNode& settings, const GraphHandleValues& values,
                                                  const GraphHandleContext& context) {
  const auto pivot = space_origin(settings, settings, Space::pivot, values, context);
  const auto x = number(values, kGraphTransformPivotX), y = number(values, kGraphTransformPivotY);
  if (!pivot || !x || !y) return std::nullopt;
  return Point{pivot->x - *x, pivot->y - *y};
}

}  // namespace vecto::core
