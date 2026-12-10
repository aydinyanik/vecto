  if(schema>=67) {
    const auto* roles=root.member("attachment_roles");const auto* tags=root.member("attachment_tags");
    if(!expect_kind(roles,Json::Kind::array,"attachment_roles",error)||!expect_kind(tags,Json::Kind::array,"attachment_tags",error))return invalid(error);
    for(const auto& encoded:roles->array) {
      AttachmentRole r;if(!read_string(encoded,"id",r.id,error)||!read_string(encoded,"name",r.name,error))return invalid(error);
      decoded.attachment_roles_.push_back(std::move(r));
    }
    for(const auto& encoded:tags->array) {
      AttachmentTag t;if(!read_string(encoded,"id",t.id,error)||!read_string(encoded,"owner",t.owner,error)||
          !read_string(encoded,"role",t.role,error))return invalid(error);
      const auto* b=encoded.member("bounds");if(!b)return invalid("Missing attachment placement");
      if(b->kind==Json::Kind::array&&b->array.size()==2&&b->array[0].kind==Json::Kind::number&&b->array[1].kind==Json::Kind::number)
        t.parent_bounds=Point{b->array[0].number,b->array[1].number};
      else if(b->kind!=Json::Kind::null)return invalid("Invalid attachment placement");
      decoded.attachment_tags_.push_back(std::move(t));
    }
  }
  const auto* worlds = root.member("physics_worlds");
  const auto* bodies = root.member("rigid_bodies");
  if (!expect_kind(worlds, Json::Kind::array, "physics_worlds", error) ||
      !expect_kind(bodies, Json::Kind::array, "rigid_bodies", error)) return invalid(error);
  for (const auto& encoded : worlds->array) {
    PhysicsWorldIntent world;
    double start_seconds{}, rate{}, substeps{};
    if (!read_string(encoded, "id", world.id, error) ||
        !read_string(encoded, "artboard", world.artboard, error) ||
        !read_number(encoded, "units_per_meter", world.units_per_meter, error) ||
        !read_number(encoded, "origin_x", world.origin.x, error) ||
        !read_number(encoded, "origin_y", world.origin.y, error) ||
        !read_number(encoded, "start_frame", start_seconds, error) ||
        !read_number(encoded, "tick_rate", rate, error) ||
        !read_number(encoded, "substeps", substeps, error) ||
        !read_bool(encoded, "multithreading", world.multithreading, error) ||
        start_seconds < -1000000000 || start_seconds > 1000000000 || std::floor(start_seconds) != start_seconds ||
        (rate != 60 && rate != 120) ||
        (substeps != 1 && substeps != 2 && substeps != 4 && substeps != 8))
      return invalid("invalid physics world");
    world.start_frame = static_cast<std::int32_t>(start_seconds);
    world.tick_rate = static_cast<std::uint32_t>(rate);
    world.substeps = static_cast<std::uint32_t>(substeps);
    // The gravity is a field of the world record.
    records.push_back({AuthoredRecord::physics_world, world.artboard, {}, &encoded});
    decoded.physics_worlds_.push_back(world);
  }
  for (const auto& encoded : bodies->array) {
    RigidBodyIntent body;
    std::string mode;
    if (!read_string(encoded, "id", body.id, error) ||
        !read_string(encoded, "owner", body.owner, error) ||
        !read_string(encoded, "mode", mode, error) || (mode != "static" && mode != "dynamic" && mode != "kinematic"))
      return invalid("invalid rigid body");
    body.mode = mode == "kinematic" ? RigidBodyMode::kinematic : mode == "static" ? RigidBodyMode::static_body : RigidBodyMode::dynamic;
    // A particle system's record carries its body's particle channels.
    const bool particle = particle_physics_owner(decoded, body.owner);
    // The soft-body numbers are fields of the rigid body record.
    for (const auto& field : kPhysicsNumbers) {
      if (rigid_body_record_number(field.id) || (particle && particle_physics_number(field.id))) continue;
      if (!read_number(encoded, field.id, body.*field.member, error)) return invalid(error);
    }
    records.push_back({AuthoredRecord::rigid_body, body.owner, {}, &encoded});
    if (!particle) {
      std::string shape;
      if (!read_string(encoded, "collision_shape", shape, error) ||
          (shape != "filled_region" && shape != "convex_hull" && shape != "soft_body")) return invalid("invalid collision shape mode");
      body.collision_shape = shape == "soft_body" ? CollisionShapeMode::soft_body : shape == "convex_hull" ? CollisionShapeMode::convex_hull : CollisionShapeMode::filled_region;
      for (const auto& [key, member] : std::array{
          std::pair{"enabled", &RigidBodyIntent::enabled},
          std::pair{"fixed_rotation", &RigidBodyIntent::fixed_rotation},
          std::pair{"allow_sleep", &RigidBodyIntent::allow_sleep},
          std::pair{"bullet", &RigidBodyIntent::bullet}}) {
        const auto* value = encoded.member(key);
        if (!expect_kind(value, Json::Kind::boolean, key, error)) return invalid(error);
        body.*member = value->boolean;
      }
    }
    if (schema >= 75) {
      const auto* link = encoded.member("settings_link");
      if (!link || (link->kind != Json::Kind::null && link->kind != Json::Kind::string))
        return invalid("Invalid physics settings link");
      if (link->kind == Json::Kind::string) body.settings_link = Uuid{link->string};
    }
    decoded.rigid_bodies_.push_back(body);
  }
  const auto* bakes=root.member("physics_bakes");
  if (!expect_kind(bakes,Json::Kind::array,"physics_bakes",error)) return invalid(error);
  std::set<std::string> owners;
  for (const auto& encoded:bakes->array) {
    PhysicsBakeIntent bake; double first{},last{};
    const auto* stale=encoded.member("stale"); const auto* source_tracks=encoded.member("source_tracks");
    if (!read_string(encoded,"owner",bake.owner,error) ||
        !owners.insert(bake.owner.text()).second || !read_number(encoded,"first",first,error) ||
        !read_number(encoded,"last",last,error) || first < -1000000000 || last>1000000000 ||
        first>last || std::floor(first)!=first || std::floor(last)!=last ||
        !expect_kind(stale,Json::Kind::boolean,"bake stale",error) ||
        !expect_kind(source_tracks,Json::Kind::array,"bake source tracks",error)) return invalid("Invalid physics bake source");
    bake.first=std::int32_t(first); bake.last=std::int32_t(last); bake.stale=stale->boolean;
    auto source=std::make_shared<PhysicsBakeSource>();
    // Backups preserve original identities, which may also exist in active baked tracks.
    std::set<std::string> backup_ids;
    std::set<std::pair<std::string,std::string>> track_addresses;
    for (const auto& encoded_track:source_tracks->array) {
      AnimationTrack track;
      const auto result=read_animation_track(encoded_track,track,backup_ids,track_addresses);
      if (!result.ok) return result;
      source->tracks.push_back(std::move(track));
    }
    const auto* clones=encoded.member("clones");
    if(!expect_kind(clones,Json::Kind::array,"bake clones",error))return invalid(error);
    for(const auto& entry:clones->array) {
      PhysicsCloneBake clone;const auto* base=entry.member("base");
      // Position and rotation are fields of the clone bake record.
      if(!read_string(entry,"path",clone.path,error)||!expect_kind(base,Json::Kind::object,"clone base",error)||
          !read_number(*base,kTransformScaleX,clone.base.scale.x,error)||!read_number(*base,kTransformScaleY,clone.base.scale.y,error)||
          !read_number(*base,kTransformOriginX,clone.base.origin.x,error)||!read_number(*base,kTransformOriginY,clone.base.origin.y,error)||
          !read_coefficients(*base,"transform.affine",clone.base.affine,error))return invalid("Invalid clone bake pose");
      records.push_back({AuthoredRecord::clone_bake,bake.owner,{Uuid{clone.path}},base});
      bake.clones.push_back(std::move(clone));
    }
    bake.source=std::move(source); decoded.physics_bakes_.push_back(std::move(bake));
  }

#include "serialization_rope_decode.inc"
#include "serialization_fluid_decode.inc"
