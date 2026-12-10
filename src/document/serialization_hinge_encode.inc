  for (const auto& hinge : document.physics_constraints_) {
    write_common("hinge", hinge);
    write_children(hinge.children);
    stream << "]"
        << ",\"version\":" << hinge.version;
    // Motor numbers are fields of the record.
    if(hinge.version==3||hinge.version==4)
      stream << ",\"motor_mode\":\"" << (hinge.motor.mode==MotorMode::off?"off":hinge.motor.mode==MotorMode::speed?"speed":"target") << "\"";
    // Target Spring and breakage settings are fields of the record too.
    if(hinge.version==4) {
      stream<<",\"field_assignments\":";
      write_field_assignments(stream,document,hinge.id,hinge.fields);
    }
    for (const auto& [name, e] : std::array{
        std::pair{"a",hinge.a}, std::pair{"b",hinge.b}}) {
      stream << ",\"" << name << "\":{\"owner\":";
      if(e.owner) stream << '"' << e.owner->text() << '"'; else stream << "null";
      stream << ",\"tag\":";
      if(e.tag) stream << '"' << e.tag->text() << '"'; else stream << "null";
      stream<<",\"location\":";if(e.location)stream<<'"'<<e.location->text()<<'"';else stream<<"null";
      stream << ",\"reduction\":\"" << (e.reduction==AttachmentReduction::single?"single":"centroid")
          << "\",\"x\":" << decimal(e.offset.x) << ",\"y\":" << decimal(e.offset.y)
          << ",\"external\":" << (e.external?"true":"false")
          << ",\"use_object_pivot\":" << (e.use_object_pivot?"true":"false") << '}';
    }
    for(const auto& [key,ref]:std::array{std::pair{"cloner",hinge.cloner},std::pair{"outgoing_role",hinge.outgoing_role},std::pair{"incoming_role",hinge.incoming_role}}) {
      stream<<",\""<<key<<"\":";if(ref)stream<<'"'<<ref->text()<<'"';else stream<<"null";
    }
    stream<<",\"pin_first\":"<<(hinge.pin_first?"true":"false")<<",\"pin_last\":"<<(hinge.pin_last?"true":"false");
    if(hinge.version==2||hinge.version==3||hinge.version==4) {
      const auto& s=hinge.settings;
      stream << ",\"constraint_kind\":\"" << constraint_name(s.kind) << "\"";
      for(const auto& [key,v]:std::array{
          std::pair{"rest_length",s.rest_length},std::pair{"maximum_length",s.maximum_length},
          std::pair{"axis_x",s.axis.x},std::pair{"axis_y",s.axis.y},
          std::pair{"lower_translation",s.lower_translation},std::pair{"upper_translation",s.upper_translation},
          std::pair{"frequency",s.frequency},std::pair{"damping",s.damping},
          std::pair{"angular_frequency",s.angular_frequency},std::pair{"angular_damping",s.angular_damping}})
        stream << ",\"" << key << "\":" << decimal(v);
      stream << ",\"compliant\":" << (s.compliant?"true":"false");
    }
    stream << ",\"limits_enabled\":" << (hinge.limits_enabled?"true":"false")
        << ",\"collide_connected\":" << (hinge.collide_connected?"true":"false")
        << ",\"lower_angle\":" << decimal(hinge.lower_angle)
        << ",\"upper_angle\":" << decimal(hinge.upper_angle) << '}';
    emitted_node=true;
  }
