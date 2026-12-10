        if (value.kind == GenerateModifierKind::particle_system) {
          auto& p = value.particles;
          const auto reference = [&](const Json* json, std::optional<Uuid>& output) {
            if (!json) return false;
            if (json->kind == Json::Kind::null) { output.reset(); return true; }
            if (json->kind != Json::Kind::string || !is_uuid_v7(json->string)) return false;
            output = Uuid{json->string}; return true;
          };
          if (!reference(properties->member("particle.prototypes"), p.prototypes)) return invalid("Invalid particle prototype collection");
          const auto* emitters = properties->member("particle.emitters");
          const auto* bursts = properties->member("particle.bursts");
          const auto* bindings = properties->member("particle.prototype_bindings");
          if (!expect_kind(emitters, Json::Kind::array, "particle emitters", error) || emitters->array.size() > 256 ||
              !expect_kind(bursts, Json::Kind::array, "particle bursts", error) || bursts->array.size() > 4096 ||
              !expect_kind(bindings, Json::Kind::array, "particle prototype bindings", error) || bindings->array.size() > 4096) return invalid(error);
          for (const auto& emitter : emitters->array) {
            if (emitter.kind != Json::Kind::string || !is_uuid_v7(emitter.string)) return invalid("Invalid particle emitter");
            p.emitters.push_back(Uuid{emitter.string});
          }
          // Burst and prototype weight values are fields of their entry records.
          for (const auto& encoded : bursts->array) {
            ParticleBurst burst;
            if (!expect_kind(&encoded, Json::Kind::object, "particle burst", error) ||
                !read_string(encoded, "id", burst.id, error)) return invalid(error);
            records.push_back({AuthoredRecord::particle_burst, value.id, {burst.id}, &encoded});
            p.bursts.push_back(std::move(burst));
          }
          for (const auto& encoded : bindings->array) {
            ParticlePrototypeBinding binding;
            if (!expect_kind(&encoded, Json::Kind::object, "particle prototype binding", error) ||
                !read_string(encoded, "prototype", binding.prototype, error) ||
                !reference(encoded.member("collision_proxy"), binding.collision_proxy)) return invalid(error);
            records.push_back({AuthoredRecord::particle_prototype, value.id, {binding.prototype}, &encoded});
            p.prototype_bindings.push_back(std::move(binding));
          }
        }
