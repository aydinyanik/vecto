  if(schema>=68) {
    const auto* ropes=root.member("ropes");if(!expect_kind(ropes,Json::Kind::array,"ropes",error))return invalid(error);
    for(const auto& value:ropes->array) {
      RopeIntent r;double version{};
      if(!read_string(value,"id",r.id,error)||!read_string(value,"owner",r.owner,error)||
          !read_number(value,"version",version,error)||version<1||version>4294967295.0||std::floor(version)!=version)return invalid("Invalid rope version");
      r.version=std::uint32_t(version);
      if (schema >= 75) {
        const auto* link = value.member("settings_link");
        if (!link || (link->kind != Json::Kind::null && link->kind != Json::Kind::string))
          return invalid("Invalid rope settings link");
        if (link->kind == Json::Kind::string) r.settings_link = Uuid{link->string};
      }
      const auto* enabled=value.member("enabled");const auto* pins=value.member("pins");
      if(!expect_kind(enabled,Json::Kind::boolean,"rope enabled",error)||!expect_kind(pins,Json::Kind::array,"rope pins",error))return invalid(error);
      r.enabled=enabled->boolean;
      // The stretchiness is a field of the rope record.
      for(const auto& f:kRopeNumbers) {
        if(f.member==&RopeIntent::stretchiness||
           (schema<69&&(f.member==&RopeIntent::bend_frequency||f.member==&RopeIntent::bend_damping)))continue;
        if(!read_number(value,f.id,r.*f.member,error))return invalid(error);
      }
      records.push_back({AuthoredRecord::rope,r.owner,{},&value});
      for(const auto& pin:pins->array){if(pin.kind!=Json::Kind::string)return invalid("Invalid rope pin reference");r.pin_tags.push_back(Uuid{pin.string});}
      const auto* outputs=value.member("pin_outputs");
      if(!expect_kind(outputs,Json::Kind::array,"rope pin outputs",error))return invalid(error);
      for(const auto& pin:outputs->array){if(pin.kind!=Json::Kind::string)return invalid("Invalid rope output reference");r.pin_outputs.push_back(pin.string);}
      if(schema>=69) {
        const auto* collision=value.member("self_collision");const auto* attachments=value.member("attachments");
        if(!expect_kind(collision,Json::Kind::boolean,"self_collision",error)||
            !expect_kind(attachments,Json::Kind::array,"attachments",error))return invalid(error);
        r.self_collision=collision->boolean;
        for(const auto& encoded:attachments->array) {
          RopeAttachment a;
          if(!read_string(encoded,"id",a.id,error)||!read_string(encoded,"source_tag",a.source_tag,error))return invalid(error);
          const auto* each=encoded.member("each_member");const auto* members=encoded.member("members");const auto* target=encoded.member("target");
          if(!expect_kind(each,Json::Kind::boolean,"each_member",error)||!expect_kind(members,Json::Kind::array,"members",error)||
              !expect_kind(target,Json::Kind::object,"target",error))return invalid(error);
          a.each_member=each->boolean;
          for(const auto& [key,ref]:std::array{std::pair{"owner",&a.target.owner},std::pair{"tag",&a.target.tag},std::pair{"location",&a.target.location}}) {
            const auto* id=target->member(key);if(!id)return invalid("Missing Rope attachment reference");
            if(id->kind==Json::Kind::string)*ref=Uuid{id->string};else if(id->kind!=Json::Kind::null)return invalid("Invalid Rope attachment reference");
          }
          std::string reduction;
          if(!read_string(*target,"reduction",reduction,error)||(reduction!="single"&&reduction!="centroid")||
              !read_number(*target,"x",a.target.offset.x,error)||!read_number(*target,"y",a.target.offset.y,error))return invalid("Invalid Rope target");
          a.target.reduction=reduction=="single"?AttachmentReduction::single:AttachmentReduction::centroid;
          for(const auto& [key,flag]:std::array{std::pair{"external",&a.target.external},std::pair{"use_object_pivot",&a.target.use_object_pivot}}) {
            const auto* b=target->member(key);if(!expect_kind(b,Json::Kind::boolean,key,error))return invalid(error);*flag=b->boolean;
          }
          for(const auto& m:members->array) {
            RopeAttachmentMember member;
            if(!read_string(m,"anchor",member.anchor,error)||!read_number(m,"x",member.target_offset.x,error)||
                !read_number(m,"y",member.target_offset.y,error))return invalid(error);
            const auto* s=m.member("segment");if(!s)return invalid("Missing support segment policy");
            if(s->kind==Json::Kind::string)member.segment=Uuid{s->string};else if(s->kind!=Json::Kind::null)return invalid("Invalid support segment");
            a.members.push_back(member);
          }
          r.attachments.push_back(std::move(a));
        }
      }
      decoded.ropes_.push_back(std::move(r));
    }
  }
