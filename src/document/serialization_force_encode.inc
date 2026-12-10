  for(const auto& f:document.physics_forces_) {
    // The kind, numbers and switches are fields of the force record; each target's
    // settings are fields of its entry record.
    write_common("force",f);write_children(f.children);
    stream<<"]"<<",\"noise\":";write_owned_noise(stream,document,AuthoredRecord::force_noise,f.id,f.noise,"profile.force-noise-remap.point.*.");
    stream<<",\"field_assignments\":";write_field_assignments(stream,document,f.id,f.fields);
    stream<<",\"targets\":[";
    bool comma=false;
    for(const auto& t:f.targets) {
      if(comma)stream<<',';
      comma=true;
      stream<<"{\"owner\":\""<<escaped(t.owner.text())<<'"';
      bool first=false;
      write_authored_record(stream,document,AuthoredRecord::force_target,f.id,{t.owner},",",first);
      stream<<",\"tag\":";
      if(t.tag)stream<<'"'<<escaped(t.tag->text())<<'"';else stream<<"null";
      stream<<'}';
    }
    stream<<"],\"exclusions\":[";comma=false;
    for(const auto& id:f.exclusions){if(comma)stream<<',';comma=true;stream<<'"'<<escaped(id.text())<<'"';}
    stream<<"]}";emitted_node=true;
  }
