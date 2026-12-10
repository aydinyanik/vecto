        if (edit.id == kBoneLength) {
          const auto* n = std::get_if<double>(&edit.value);
          const auto base = bone_length_value(candidate, id);
          if (!n || !base) return failure("Bone length requires a numeric value");
          const double next = edited_number(*base, *n, edit.mode);
          if (!set_bone_length(candidate, id, next)) return failure("Bone length must be positive");
          // Child Bones whose authored pivot sits on the old tip stay connected;
          // offset children and carried artwork keep their placement.
          const auto* listed = candidate.children_of(id);
          const auto children = listed ? *listed : std::vector<Uuid>{};
          for (const auto& child : children) {
            auto* t = bone_of(candidate, child) ? candidate.mutable_transform(child) : nullptr;
            const double tolerance = 1e-6 * std::max(1.0, std::abs(*base));
            if (!t || t->affine || candidate.effective_lock(child, LockScope::transform) ||
                std::abs(t->position.x - *base) > tolerance || std::abs(t->position.y) > tolerance) continue;
            t->position.x += next - *base;
            changed_ids.insert(child.text());
            bone_pivot_shifts.emplace_back(child, next - *base);
          }
        } else {
          const auto current = bone_property_value(candidate, id, edit.id);
          if (!current) return failure("This object does not support the bone property");
          AnimationValue value;
          if (const auto* n = std::get_if<double>(&edit.value)) {
            const auto* base = std::get_if<double>(&*current);
            if (!base) return failure("Bone parameter requires a numeric value");
            value = edited_number(*base, *n, edit.mode);
          } else if (const auto* b = std::get_if<bool>(&edit.value)) value = *b;
          else return failure("Invalid bone parameter value");
          if (!set_bone_property(candidate, id, edit.id, value))
            return failure("Invalid bone value: limits require Min Angle <= Max Angle");
        }
