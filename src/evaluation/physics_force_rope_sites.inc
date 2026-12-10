      const auto rope=std::ranges::find(def.ropes,target.owner,&PhysicsDefinition::Rope::owner);
      if(rope!=def.ropes.end()) {
        if((source->kind==ForceKind::torque&&!f.kind_track)||target.application==ForceApplication::local_point) {
          report("Ropes support whole length or tagged spans, without rigid torque or local-point application");continue;
        }
        std::vector<Uuid> segments;
        if(target.application==ForceApplication::selected_anchors) {
          const auto* path=doc.find_path(target.owner);
          if(!path||!target.tag){report("Tagged rope spans need a Curve selection tag");continue;}
          const auto tag=std::ranges::find(path->point_selection_tags,*target.tag,&PointSelectionTag::id);
          if(tag==path->point_selection_tags.end()){report("Missing rope span selection tag");continue;}
          for(const auto& c:path->contours)for(std::size_t i=0;i<c.segments.size();++i)
            if(i+1<c.anchors.size()&&tag->contains(c.anchors[i].id)&&tag->contains(c.anchors[i+1].id))segments.push_back(c.segments[i]);
        }
        const auto covered=[&](const auto& strand,std::size_t i){return target.application==ForceApplication::center||
          std::ranges::find(segments,strand.intervals[i].segment)!=segments.end();};
        double length{};
        for(const auto& strand:def.ropes)if(strand.owner==target.owner)
          for(std::size_t i=0;i<strand.intervals.size();++i)if(covered(strand,i))length+=strand.intervals[i].length;
        if(length<=0){report("Selection covers no rope spans; both source endpoints must be selected");continue;}
        for(const auto& strand:def.ropes)if(strand.owner==target.owner)
        for(std::size_t i=0;i<strand.bodies.size();++i)if(covered(strand,i)) {
          const auto body=bodies.find(strand.bodies[i]);if(body==bodies.end())continue;
          append_site({body->second,{},target.multiplier*strand.intervals[i].length/length,
            true,stable_key(strand.intervals[i].segment),true,target.multiplier});
        }
        if(f.sites.size()>8192){report("Force exceeds 8192 application sites");valid=false;break;}
        continue;
      }
