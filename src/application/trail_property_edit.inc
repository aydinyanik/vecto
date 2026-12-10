  if (edit.id.starts_with("trail.")) {
    if (generate.kind != GenerateModifierKind::trail) return failure("Ineligible Trail parameter");
#define TRAIL_CHOICE(M, PARSE) \
    if (edit.id == "trail." #M) { \
      const auto* name = std::get_if<std::string>(&edit.value); \
      const auto value = name ? PARSE(*name) : std::nullopt; \
      if (!value) return failure("Invalid Trail " #M); \
      generate.trail.M = *value; return success(); \
    }
    TRAIL_CHOICE(trace, parse_trail_trace)
    TRAIL_CHOICE(length_mode, parse_trail_length_mode)
    TRAIL_CHOICE(remap_by, parse_trail_remap_by)
#undef TRAIL_CHOICE
    if (edit.id == "trail.retract_at_rest" || edit.id == "trail.limit_speed_distance") {
      const auto* value = std::get_if<bool>(&edit.value);
      if (!value) return failure("Trail option requires a Boolean");
      (edit.id == "trail.retract_at_rest" ? generate.trail.retract_at_rest : generate.trail.limit_speed_distance) = *value;
      return success();
    }
#define VECTO_TRAIL_NUMBER(M, L, LOW, HIGH, D) \
    if (edit.id == "trail." #M) { \
      const auto* value = std::get_if<double>(&edit.value); \
      if (!value || !is_finite(*value)) return failure("Trail requires a finite number"); \
      const double next = edited(generate.trail.M, *value, edit.mode); \
      if (!is_finite(next) || next < LOW || next > HIGH) return failure("Trail value is out of range"); \
      generate.trail.M = next; return success(); \
    }
#include "vecto/core/trail_numbers.inc"
#undef VECTO_TRAIL_NUMBER
    return failure("Unknown Trail parameter");
  }
