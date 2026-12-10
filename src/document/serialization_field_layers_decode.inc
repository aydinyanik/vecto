    // A node's field layers (`effect` null, owner: the node) or an effect's (owner:
    // the style definition at position `index`). The channels are fields of each
    // layer's record; the whole layer stack is validated with the document.
    auto read_field_assignments = [&](const Json* encoded, std::vector<FieldAssignment>& assignments,
                                      const Uuid& owner, const Uuid* effect = nullptr, std::uint32_t index = 0, bool material_tag = false,
                                      bool graph_node = false) {
      if (!expect_kind(encoded, Json::Kind::array, "field layers", error) || encoded->array.size() > 256) return false;
      for (const auto& item : encoded->array) {
        FieldAssignment layer;
        double kind{};
        if (item.kind != Json::Kind::object ||
            !read_string(item, "id", layer.id, error) || !is_uuid_v7(layer.id.text()) ||
            !identities.insert(layer.id.text()).second ||
            !read_string(item, "field", layer.field_id, error) ||
            !read_string(item, "name", layer.name, error) ||
            !read_number(item, "kind", kind, error) || kind < 0 || kind > 7 || std::floor(kind) != kind) return false;
        const auto* parent = item.member("parent");
        if (!parent) return false;
        if (parent->kind == Json::Kind::string) layer.parent_id = Uuid{parent->string};
        else if (parent->kind != Json::Kind::null) return false;
        layer.kind = static_cast<FieldLayerKind>(kind);
        const auto ids = effect ? std::array<Uuid, 3>{*effect, layer.id} : std::array<Uuid, 3>{layer.id};
        records.push_back({graph_node ? AuthoredRecord::graph_node_field_layer :
                           material_tag ? AuthoredRecord::material_tag_field_layer : effect ? AuthoredRecord::effect_field_layer : AuthoredRecord::field_layer, owner, ids,
                           &item, index});
        if (!read_record_profile(item.member("remap"), layer.remap, owner,
                                 graph_node ? "graph_node.*.field.layer.*.point.*." :
                                 material_tag ? "surface_material_tag.*.field.layer.*.point.*." : effect ? "effect.*.field.layer.*.point.*." : "field.layer.*.point.*.", ids, index))
          return false;
        const auto* targets = item.member("targets");
        if (!expect_kind(targets, Json::Kind::array, "field layer targets", error)) return false;
        layer.target_properties.clear();
        for (const auto& target : targets->array) {
          if (target.kind != Json::Kind::string) return false;
          layer.target_properties.push_back(target.string);
        }
        assignments.push_back(std::move(layer));
      }
      return true;
    };
