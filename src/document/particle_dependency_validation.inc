      if (generator->kind == GenerateModifierKind::particle_system) {
        for (const auto& source : generator->particles.emitters)
          if (!self(self, source, visiting, done)) return false;
        if (generator->particles.prototypes && !self(self, *generator->particles.prototypes, visiting, done)) return false;
        for (const auto& binding : generator->particles.prototype_bindings)
          if (binding.collision_proxy && !self(self, *binding.collision_proxy, visiting, done)) return false;
      }
