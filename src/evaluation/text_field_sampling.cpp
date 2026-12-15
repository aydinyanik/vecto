// A Text object's Fields list (docs/features/data-sources.md 9.5, 9.6).
#include "text_field_sampling.hpp"

#include "data_source_field_sampler.hpp"
#include "effector_field_evaluator.hpp"
#include "vecto/core/data_source_field.hpp"
#include "vecto/core/data_table.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/text_field_targets.hpp"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace vecto::core {
namespace {

// Size and tracking stay within what the Text record accepts.
constexpr double kMaximumSampledSize = 100000.0;
constexpr double kMaximumSampledTracking = 100000.0;

using RunningValue = std::variant<double, std::string>;

// One Text Content stack read top to bottom: runs of numeric layers combine through the
// existing numeric layer math, text layers replace the running value.
class TextContentStack final {
 public:
  TextContentStack(const EvalContext& eval, const Document& document, AffineTransform inverse)
      : eval_(eval), document_(document), inverse_(inverse) {}

  // nullopt: a numeric run could not be prepared.
  std::optional<std::optional<RunningValue>> evaluate(const std::vector<FieldAssignment>& layers, RunningValue running) {
    bool changed{};
    std::vector<FieldAssignment> run;
    const auto flush = [&] {
      if (run.empty()) return true;
      auto sampler = prepare_field_stack_sampler(eval_, document_, inverse_, run);
      run.clear();
      if (!sampler) return false;
      const auto* number = std::get_if<double>(&running);
      const auto result = sampler.evaluate(number ? *number : 0.0, {}, 0, {}, {}, kTextFieldContent);
      // A numeric value arriving on a text running value replaces it.
      if (!number && !result.has_value) return true;
      running = result.weighted();
      changed = true;
      return true;
    };
    for (const auto& root : roots(layers)) {
      const auto& layer = layers[root.front()];
      if (!text_valued_layer(document_, layer)) {
        for (const auto index : root) {
          auto numeric = layers[index];
          // Numeric Fields on a Text-typed layer still combine as numbers.
          if (numeric.value_type == FieldValueType::text) numeric.value_type = FieldValueType::scalar;
          run.push_back(std::move(numeric));
        }
        continue;
      }
      if (!flush()) return std::nullopt;
      if (!layer.enabled || layer.strength <= 0.0) continue;
      if (auto text = read_text(layer)) {
        running = std::move(*text);
        changed = true;
      }
    }
    if (!flush()) return std::nullopt;
    if (!changed) return std::optional<RunningValue>{};
    return std::optional<RunningValue>{std::move(running)};
  }

 private:
  // Top-level layers in list order, each with the indices of its subtree.
  static std::vector<std::vector<std::size_t>> roots(const std::vector<FieldAssignment>& layers) {
    std::unordered_map<Uuid, std::size_t> position;
    std::vector<std::vector<std::size_t>> result;
    std::unordered_map<std::size_t, std::size_t> root_of;
    for (std::size_t i = 0; i < layers.size(); ++i) {
      position.emplace(layers[i].id, i);
      std::size_t root = i;
      if (layers[i].parent_id)
        if (const auto parent = position.find(*layers[i].parent_id); parent != position.end()) root = root_of[parent->second];
      root_of[i] = root;
      if (root == i) {
        result.push_back({i});
      } else {
        for (auto& tree : result)
          if (tree.front() == root) tree.push_back(i);
      }
    }
    return result;
  }

  std::optional<std::string> read_text(const FieldAssignment& layer) const {
    const auto* field = document_.find_field(layer.field_id);
    if (!field || !field->enabled) return std::nullopt;
    const auto prepared = prepare_data_source_field(eval_, document_, *field);
    if (!prepared || !prepared->table) return std::nullopt;
    auto read = read_data_source_field(field->data_source, *prepared->table, prepared->column, prepared->decimal,
                                       field_layer_ordinal(eval_, layer));
    return std::move(read.text);
  }

  const EvalContext& eval_;
  const Document& document_;
  AffineTransform inverse_;
};

std::shared_ptr<const FieldStackSampler> color_sampler(const EvalContext& eval, const Document& document,
                                                       AffineTransform inverse, const TextIntent& text,
                                                       std::string_view property, bool& failed) {
  const auto layers = field_layers_for_target(text.field_assignments, property);
  if (layers.empty()) return nullptr;
  auto sampler = prepare_field_stack_sampler(eval, document, inverse, layers);
  if (!sampler || !sampler.colors) {
    failed = !sampler;
    return nullptr;
  }
  return std::make_shared<const FieldStackSampler>(std::move(sampler));
}

Color sampled_color(const FieldStackSampler& sampler, Color base, std::string_view property) {
  const auto color = sampler.colors(base, {}, 0, {}, {}, property);
  if (!color.has_value) return base;
  const auto weight = color.mask_weight();
  const auto from = color_in_space(base, color.value.space);
  return {from.red + (color.value.red - from.red) * weight, from.green + (color.value.green - from.green) * weight,
          from.blue + (color.value.blue - from.blue) * weight, from.alpha + (color.value.alpha - from.alpha) * weight,
          color.value.space};
}

}  // namespace

std::uint32_t field_layer_ordinal(const EvalContext& eval, const FieldAssignment& layer) noexcept {
  if (!eval.clone_space || layer.clone_space == FieldCloneSpace::document) return 0;
  const auto ordinal = clone_space_ordinal(*eval.clone_space, layer.clone_space == FieldCloneSpace::final_clone);
  return static_cast<std::uint32_t>(std::min<std::uint64_t>(ordinal, 0xffffffffULL));
}

TextFieldSampling sample_text_fields(const EvalContext& eval, const Document& document, TextIntent& sampled,
                                     AffineTransform world) {
  TextFieldSampling result;
  if (sampled.field_assignments.empty()) return result;
  const TextIntent base = sampled;
  const auto failed = [&] {
    sampled = base;
    return TextFieldSampling{{}, {}, EvaluationWarning{base.id, "Text Field stack could not be prepared; the text is shown as authored", false}};
  };
  const auto world_inverse = inverse(world);
  if (!world_inverse) return failed();
  for (const auto property : {kTextFieldSize, kTextFieldTracking}) {
    const auto layers = field_layers_for_target(base.field_assignments, property);
    if (layers.empty()) continue;
    const auto sampler = prepare_field_stack_sampler(eval, document, *world_inverse, layers);
    if (!sampler) return failed();
    if (property == kTextFieldSize) {
      const auto value = sampler.evaluate(base.size, {}, 0, {}, {}, property).weighted();
      sampled.size = std::clamp(value, 0.0, kMaximumSampledSize);
    } else {
      const auto value = sampler.evaluate(base.tracking, {}, 0, {}, {}, property).weighted();
      sampled.tracking = std::clamp(value, -kMaximumSampledTracking, kMaximumSampledTracking);
    }
  }
  if (const auto layers = field_layers_for_target(base.field_assignments, kTextFieldContent); !layers.empty()) {
    // Authored text that parses as a number counts as a number (9.5).
    RunningValue running = base.content;
    if (const auto number = text_field_number(base.content, base.field_decimal_sign)) running = *number;
    TextContentStack stack(eval, document, *world_inverse);
    const auto value = stack.evaluate(layers, std::move(running));
    if (!value) return failed();
    if (*value) {
      const auto* number = std::get_if<double>(&**value);
      const auto content = number ? format_text_field_number(*number, base.field_decimals, base.field_decimal_sign)
                                  : std::get<std::string>(**value);
      // Spans and ranges follow the edit; text that is not valid UTF-8 keeps the authored text.
      if (content != sampled.content && !edit_text_content(sampled, content)) sampled.content = base.content;
    }
  }
  bool color_failed{};
  result.fill = color_sampler(eval, document, *world_inverse, base, kTextFieldFillColor, color_failed);
  result.stroke = color_sampler(eval, document, *world_inverse, base, kTextFieldStrokeColor, color_failed);
  if (color_failed) return failed();
  return result;
}

void apply_text_field_colors(const TextFieldSampling& sampling, DrawItem& item) {
  if (!sampling.fill && !sampling.stroke) return;
  // The first fill and stroke of the resolved program, and of any retained source layers.
  const auto recolor = [&](auto values) {
    bool fill_done = !sampling.fill;
    bool stroke_done = !sampling.stroke;
    for (auto& entry : values) {
      if (!fill_done && entry.kind == AppearanceEntryKind::fill) {
        entry.color = sampled_color(*sampling.fill, entry.color, kTextFieldFillColor);
        fill_done = true;
      } else if (!stroke_done && entry.kind == AppearanceEntryKind::stroke) {
        entry.color = sampled_color(*sampling.stroke, entry.color, kTextFieldStrokeColor);
        stroke_done = true;
      }
    }
    return values;
  };
  item.appearance_program = recolor(item.appearance_program.view());
  if (!item.appearance_layers.view().empty()) item.appearance_layers = recolor(item.appearance_layers.view());
}

}  // namespace vecto::core
