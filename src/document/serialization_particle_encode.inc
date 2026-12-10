    if (generate.kind == GenerateModifierKind::particle_system) {
      const auto& p = generate.particles;
      stream << ",\n        \"particle.prototypes\": ";
      if (p.prototypes) stream << '"' << p.prototypes->text() << '"'; else stream << "null";
      stream << ",\n        \"particle.emitters\": [";
      for (std::size_t i = 0; i < p.emitters.size(); ++i) {
        if (i) stream << ',';
        stream << '"' << p.emitters[i].text() << '"';
      }
      stream << "],\n        \"particle.bursts\": [";
      for (std::size_t i = 0; i < p.bursts.size(); ++i) {
        if (i) stream << ',';
        stream << "{\"id\":\"" << p.bursts[i].id.text() << '"';
        bool first = false;
        write_authored_record(stream, document, AuthoredRecord::particle_burst, generate.id, {p.bursts[i].id}, ",", first);
        stream << '}';
      }
      stream << "],\n        \"particle.prototype_bindings\": [";
      for (std::size_t i = 0; i < p.prototype_bindings.size(); ++i) {
        if (i) stream << ',';
        const auto& binding = p.prototype_bindings[i];
        stream << "{\"prototype\":\"" << binding.prototype.text() << '"';
        bool first = false;
        write_authored_record(stream, document, AuthoredRecord::particle_prototype, generate.id, {binding.prototype},
                              ",", first);
        stream << ",\"collision_proxy\":";
        if (binding.collision_proxy) stream << '"' << binding.collision_proxy->text() << '"'; else stream << "null";
        stream << '}';
      }
      stream << ']';
    }
