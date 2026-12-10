  if (edit.id.starts_with("particle.")) {
    if (generate.kind != GenerateModifierKind::particle_system)
      return failure("Ineligible Particle System parameter");
    if (edit.id == "particle.burst.add") {
      if (generate.particles.bursts.size() >= 4096) return failure("Particle burst limit reached");
      generate.particles.bursts.emplace_back(); return success();
    }
    if (edit.id.starts_with("particle.burst.") && edit.id.ends_with(".remove")) {
      const auto id = particle_component_identity(edit.id, "particle.burst.");
      if (!id) return failure("Invalid particle burst");
      std::erase_if(generate.particles.bursts, [&](const auto& burst) { return burst.id == *id; });
      return success();
    }
    if (edit.id == "particle.emitter.add") {
      const auto* value = std::get_if<std::string>(&edit.value);
      if (!value || !is_uuid_v7(*value)) return failure("Assign a vector emitter");
      const Uuid id{*value};
      if (std::ranges::find(generate.particles.emitters, id) == generate.particles.emitters.end()) generate.particles.emitters.push_back(id);
      return success();
    }
    if (edit.id.starts_with("particle.emitter.")) {
      const auto id = particle_component_identity(edit.id, "particle.emitter.");
      if (!id) return failure("Invalid emitter role");
      if (edit.id.ends_with(".remove")) { std::erase(generate.particles.emitters, *id); return success(); }
      if (edit.id.ends_with(".source")) {
        const auto* value = std::get_if<std::string>(&edit.value);
        if (!value || (!value->empty() && !is_uuid_v7(*value))) return failure("Invalid emitter source");
        auto at = std::ranges::find(generate.particles.emitters, *id);
        if (at == generate.particles.emitters.end()) return failure("Emitter role disappeared");
        if (value->empty()) generate.particles.emitters.erase(at); else *at = Uuid{*value};
        return success();
      }
    }
    if (edit.id == "particle.color") {
      const auto* value = std::get_if<Color>(&edit.value);
      if (!value || !valid_color(*value)) return failure("Invalid particle color");
      generate.particles.color = *value; return success();
    }
    if (edit.id.starts_with("particle.burst.") || edit.id.starts_with("particle.prototype.")) {
      if (const auto id = particle_component_identity(edit.id, "particle.prototype."); id &&
          std::ranges::find(generate.particles.prototype_bindings, *id, &ParticlePrototypeBinding::prototype) == generate.particles.prototype_bindings.end())
        generate.particles.prototype_bindings.push_back({*id, 1, {}});
      bool valid{};
      const bool found = visit_particle_component(generate.particles, edit.id,
          [&](auto& target, double low, double high, bool integral) {
        if constexpr (std::is_same_v<std::remove_cvref_t<decltype(target)>, bool>) {
          if (const auto* value = std::get_if<bool>(&edit.value)) { target = *value; valid = true; }
        } else if (const auto* value = std::get_if<double>(&edit.value)) {
          const double next = edited(target, *value, edit.mode);
          if (std::isfinite(next) && next >= low && next <= high && (!integral || std::floor(next) == next)) {
            target = next; valid = true;
          }
        }
        return true;
      });
      if (found) return valid ? success() : failure("Invalid particle component value");
      for (auto& binding : generate.particles.prototype_bindings)
        if (edit.id == particle_prototype_property(binding.prototype, "collision_proxy")) {
          const auto* value = std::get_if<std::string>(&edit.value);
          if (!value || (!value->empty() && !is_uuid_v7(*value))) return failure("Invalid particle collision proxy");
          binding.collision_proxy = value->empty() ? std::nullopt : std::optional{Uuid{*value}};
          return success();
        }
      return failure("Particle component is no longer available");
    }
#define VECTO_PARTICLE_NUMBER(M, L, LOW, HIGH, D, I) \
    if (edit.id == "particle." #M) { \
      const auto* value = std::get_if<double>(&edit.value); \
      if (!value || !is_finite(*value)) return failure("Particle System requires a finite number"); \
      const double next = edited(generate.particles.M, *value, edit.mode); \
      if (!is_finite(next) || next < LOW || next > HIGH || (I && std::floor(next) != next)) \
        return failure("Particle System value is out of range"); \
      generate.particles.M = next; return success(); \
    }
#include "vecto/core/particle_numbers.inc"
#undef VECTO_PARTICLE_NUMBER
#define VECTO_PARTICLE_CHOICE(M, L, T, D, ...) \
    if (edit.id == "particle." #M) { \
      const auto* name = std::get_if<std::string>(&edit.value); \
      const auto value = name ? parse_particle_##M(*name) : std::nullopt; \
      if (!value) return failure("Invalid Particle System " #M); \
      generate.particles.M = *value; return success(); \
    }
#include "vecto/core/particle_choices.inc"
#undef VECTO_PARTICLE_CHOICE
    if (edit.id == "particle.emission_enabled" || edit.id == "particle.particle_collisions" ||
        edit.id == "particle.use_document_gravity") {
      const auto* value = std::get_if<bool>(&edit.value);
      if (!value) return failure("Particle System option requires a Boolean");
      (edit.id == "particle.emission_enabled" ? generate.particles.emission_enabled :
          edit.id == "particle.particle_collisions" ? generate.particles.particle_collisions :
          generate.particles.use_document_gravity) = *value;
      return success();
    }
    if (edit.id == "particle.prototypes") {
      const auto* value = std::get_if<std::string>(&edit.value);
      if (!value || (!value->empty() && !is_uuid_v7(*value))) return failure("Invalid prototype collection");
      generate.particles.prototypes = value->empty() ? std::nullopt : std::optional{Uuid{*value}};
      return success();
    }
    return failure("Unknown Particle System parameter");
  }
