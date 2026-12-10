  stream << "\n  ],\n  \"attachment_roles\": [";
  for(std::size_t i=0;i<document.attachment_roles_.size();++i) {
    const auto& r=document.attachment_roles_[i];if(i)stream<<',';
    stream<<"{\"id\":\""<<r.id.text()<<"\",\"name\":\""<<escaped(r.name)<<"\"}";
  }
  stream<<"],\n  \"attachment_tags\": [";
  for(std::size_t i=0;i<document.attachment_tags_.size();++i) {
    const auto& t=document.attachment_tags_[i];if(i)stream<<',';
    stream<<"{\"id\":\""<<t.id.text()<<"\",\"owner\":\""<<t.owner.text()<<"\",\"role\":\""<<t.role.text()<<"\",\"bounds\":";
    if(t.parent_bounds)stream<<'['<<decimal(t.parent_bounds->x)<<','<<decimal(t.parent_bounds->y)<<']';else stream<<"null";
    stream<<'}';
  }
  stream << "],\n  \"physics_worlds\": [";
  for (std::size_t i = 0; i < document.physics_worlds_.size(); ++i) {
    const auto& world = document.physics_worlds_[i];
    if (i) stream << ',';
    stream << "{\"id\":\"" << world.id.text() << "\",\"artboard\":\""
           << world.artboard.text() << '"';
    bool first = false;
    write_authored_record(stream, document, AuthoredRecord::physics_world, world.artboard, {}, ",", first);
    stream << ",\"units_per_meter\":" << decimal(world.units_per_meter)
           << ",\"start_frame\":" << world.start_frame
           << ",\"tick_rate\":" << world.tick_rate << ",\"substeps\":" << world.substeps
           << ",\"multithreading\":" << (world.multithreading ? "true" : "false")
           << ",\"origin_x\":" << decimal(world.origin.x)
           << ",\"origin_y\":" << decimal(world.origin.y) << '}';
  }
  stream << "],\n  \"rigid_bodies\": [";
  for (std::size_t i = 0; i < document.rigid_bodies_.size(); ++i) {
    const auto& body = document.rigid_bodies_[i];
    // A particle system's record carries its body's particle channels.
    const bool particle = particle_physics_owner(document, body.owner);
    if (i) stream << ',';
    stream << "{\"id\":\"" << body.id.text() << "\",\"owner\":\"" << body.owner.text()
           << "\",\"mode\":\"" << (body.mode == RigidBodyMode::kinematic ? "kinematic" : body.mode == RigidBodyMode::dynamic ? "dynamic" : "static") << '"';
    if (!particle) stream << ",\"enabled\":" << (body.enabled ? "true" : "false");
    stream << ",\"settings_link\":";
    if (body.settings_link) stream << '"' << body.settings_link->text() << '"'; else stream << "null";
    // The soft-body numbers are fields of the rigid body record.
    for (const auto& field : kPhysicsNumbers)
      if (!rigid_body_record_number(field.id) && (!particle || !particle_physics_number(field.id)))
        stream << ",\"" << field.id << "\":" << decimal(body.*field.member);
    bool first = false;
    write_authored_record(stream, document, AuthoredRecord::rigid_body, body.owner, {}, ",", first);
    if (particle) { stream << '}'; continue; }
    stream << ",\"collision_shape\":\"" << (body.collision_shape == CollisionShapeMode::soft_body ? "soft_body" : body.collision_shape == CollisionShapeMode::convex_hull ? "convex_hull" : "filled_region") << '"';
    stream << ",\"fixed_rotation\":" << (body.fixed_rotation ? "true" : "false")
           << ",\"allow_sleep\":" << (body.allow_sleep ? "true" : "false")
           << ",\"bullet\":" << (body.bullet ? "true" : "false") << '}';
  }
  stream << "],\n  \"physics_bakes\": [";
  for (std::size_t i=0;i<document.physics_bakes_.size();++i) {
    const auto& bake=document.physics_bakes_[i]; if(i) stream<<',';
    stream<<"{\"owner\":\""<<bake.owner.text()<<"\",\"first\":"<<bake.first<<",\"last\":"<<bake.last
        <<",\"stale\":"<<(bake.stale?"true":"false")<<",\"source_tracks\":[";
    for (std::size_t j=0;j<bake.source->tracks.size();++j) {
      if(j) stream<<',';
      write_animation_track(stream,bake.source->tracks[j]);
    }
    stream<<"],\"clones\":[";
    for(std::size_t j=0;j<bake.clones.size();++j) {
      const auto& clone=bake.clones[j];if(j)stream<<',';
      stream<<"{\"path\":\""<<clone.path<<"\",\"base\":{";write_clone_pose(stream,document,bake.owner,clone);stream<<"}}";
    }
    stream<<"]}";
  }

#include "serialization_rope_encode.inc"
#include "serialization_fluid_encode.inc"
