        // The kind, numbers and switches are fields of the force record.
        PhysicsForceIntent f;
        if(!read_common(node,f)||!read_children(node,f.children)||
            !read_owned_noise(node.member("noise"),f.noise,AuthoredRecord::force_noise,f.id,"profile.force-noise-remap.point.*.")||!read_field_assignments(node.member("field_assignments"),f.fields,f.id))
          return invalid("Invalid force");
        const auto* targets=node.member("targets");const auto* excluded=node.member("exclusions");
        if(!expect_kind(targets,Json::Kind::array,"force targets",error)||
            !expect_kind(excluded,Json::Kind::array,"force exclusions",error)||targets->array.size()>2048||excluded->array.size()>2048)
          return invalid("Invalid force references");
        for(const auto& item:targets->array) {
          ForceTarget t;
          if(!read_string(item,"owner",t.owner,error))return invalid("Invalid force target");
          records.push_back({AuthoredRecord::force_target,f.id,{t.owner},&item});
          const auto* tag=item.member("tag");
          if(!tag)return invalid("Missing force tag");
          if(tag->kind==Json::Kind::string)t.tag=Uuid{tag->string};else if(tag->kind!=Json::Kind::null)return invalid("Invalid force tag");
          f.targets.push_back(std::move(t));
        }
        for(const auto& item:excluded->array){if(item.kind!=Json::Kind::string)return invalid("Invalid force exclusion");f.exclusions.push_back(Uuid{item.string});}
        decoded.append(decoded.physics_forces_, std::move(f));
