        if (edit.id.starts_with("growth.")) {
          const auto* track = candidate.find_container_animation_track(id, edit.id);
          if (track ? track->enabled : timeline_.auto_key) {
            if (!animation_component_editable(candidate, {id, edit.id}))
              return failure("Growth animation is locked");
            auto generate = *generate_source;
            // Only use the sampled requested channel for relative edits; none of
            // the evaluated companion settings are written back to authored intent.
            if (track) if (const auto sampled = sample_track(*track, timeline_.current_frame)) {
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K) \
              if (edit.id == "growth." #M) { if constexpr (I) generate.growth.M = static_cast<double>(std::get<std::int64_t>(*sampled)); else generate.growth.M = std::get<double>(*sampled); }
#define VECTO_GROWTH_BOOL(M, L, S, D, K) if (edit.id == "growth." #M) generate.growth.M = std::get<bool>(*sampled);
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
            }
            const auto applied = apply_generate_property_edit(generate, edit);
            if (!applied.ok) return applied;
            AnimationValue value;
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K) \
            if (edit.id == "growth." #M) { if constexpr (I) value = static_cast<std::int64_t>(generate.growth.M); else value = generate.growth.M; }
#define VECTO_GROWTH_BOOL(M, L, S, D, K) if (edit.id == "growth." #M) value = generate.growth.M;
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
            primitive_keys.push_back({{}, id, edit.id, std::move(value)});
            continue;
          }
        }
