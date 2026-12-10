  stream << "],\n  \"ropes\": [";
  for(std::size_t i=0;i<document.ropes_.size();++i) {
    const auto& r=document.ropes_[i];if(i)stream<<',';
    stream<<"{\"id\":\""<<r.id.text()<<"\",\"owner\":\""<<r.owner.text()<<"\",\"version\":"<<r.version
      <<",\"enabled\":"<<(r.enabled?"true":"false");
    stream << ",\"settings_link\":";
    if (r.settings_link) stream << '"' << r.settings_link->text() << '"'; else stream << "null";
    // The stretchiness is a field of the rope record.
    for(const auto& f:kRopeNumbers)if(f.member!=&RopeIntent::stretchiness)stream<<",\""<<f.id<<"\":"<<decimal(r.*f.member);
    {bool first=false;write_authored_record(stream,document,AuthoredRecord::rope,r.owner,{},",",first);}
    stream<<",\"pins\":[";
    for(std::size_t j=0;j<r.pin_tags.size();++j){if(j)stream<<',';stream<<'"'<<r.pin_tags[j].text()<<'"';}
    stream<<"],\"pin_outputs\":[";
    for(std::size_t j=0;j<r.pin_outputs.size();++j){if(j)stream<<',';stream<<'"'<<r.pin_outputs[j]<<'"';}
    stream<<"],\"self_collision\":"<<(r.self_collision?"true":"false")<<",\"attachments\":[";
    for(std::size_t j=0;j<r.attachments.size();++j) {
      const auto& a=r.attachments[j];const auto& e=a.target;if(j)stream<<',';
      stream<<"{\"id\":\""<<a.id.text()<<"\",\"source_tag\":\""<<a.source_tag.text()<<"\",\"each_member\":"<<(a.each_member?"true":"false")<<",\"target\":{";
      bool first=true;
      for(const auto& [key,ref]:std::array{std::pair{"owner",e.owner},std::pair{"tag",e.tag},std::pair{"location",e.location}}) {
        if(!first)stream<<',';
        first=false;stream<<'"'<<key<<"\":";if(ref)stream<<'"'<<ref->text()<<'"';else stream<<"null";
      }
      stream<<",\"reduction\":\""<<(e.reduction==AttachmentReduction::single?"single":"centroid")<<"\",\"x\":"<<decimal(e.offset.x)<<",\"y\":"<<decimal(e.offset.y)
        <<",\"external\":"<<(e.external?"true":"false")<<",\"use_object_pivot\":"<<(e.use_object_pivot?"true":"false")<<"},\"members\":[";
      for(std::size_t k=0;k<a.members.size();++k) {
        const auto& m=a.members[k];if(k)stream<<',';stream<<"{\"anchor\":\""<<m.anchor.text()<<"\",\"segment\":";
        if(m.segment)stream<<'"'<<m.segment->text()<<'"';else stream<<"null";
        stream<<",\"x\":"<<decimal(m.target_offset.x)<<",\"y\":"<<decimal(m.target_offset.y)<<'}';
      }
      stream<<"]}";
    }
    stream<<"]}";
  }
