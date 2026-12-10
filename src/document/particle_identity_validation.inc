    if (!valid_particle_intent(value.particles)) return false;
    if (value.kind == GenerateModifierKind::particle_system) {
      if (!valid_particle_references(*this, value)) return false;
      for (const auto& burst : value.particles.bursts)
        if (!identities.insert(burst.id).second) return false;
    }
