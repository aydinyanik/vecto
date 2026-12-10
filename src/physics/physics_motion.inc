// Fixed-tick inputs contain only relevant immutable tracks and local transforms.
double physics_number(const std::optional<AnimationTrack>& track, double frame,
                      double base, double limit) {
  if (track) if (const auto value = sample_track(*track, frame)) {
    if (const auto* number = std::get_if<double>(&*value); number && std::isfinite(*number))
      return std::clamp(*number, -limit, limit);
    throw std::runtime_error("Invalid animated physics number");
  }
  return base;
}
struct MotionSample { AffineTransform matrix; double winding{}; bool jump{}; };
MotionSample sample_motion(const CollisionBody& body, double first, double frame) {
  MotionSample result;
  for (const auto& input : body.motion) {
    auto transform = input.base;
    for (const auto& track : input.tracks) {
      const auto value = sample_track(track, frame);
      if (!value) continue;
      const auto* number = std::get_if<double>(&*value);
      if (!number || !std::isfinite(*number)) throw std::runtime_error("Invalid Kinematic transform sample");
      if (track.property == kTransformPositionX) transform.position.x = *number;
      if (track.property == kTransformPositionY) transform.position.y = *number;
      if (track.property == kTransformRotation) transform.rotation = *number;
      transform.affine.reset();
      for (std::size_t k = 1; k < track.keys.size(); ++k)
        if (track.keys[k-1].interpolation == AnimationInterpolation::step &&
            track.keys[k].frame > first && track.keys[k].frame <= frame &&
            track.keys[k-1].value != track.keys[k].value) result.jump = true;
    }
    // A reflection above this rotation (ancestors or an animation-space prefix)
    // reverses its on-screen direction; the level's own scale applies before it.
    result.matrix = compose(result.matrix, affine_from(transform));
    const double handedness = (result.matrix.a * result.matrix.d - result.matrix.b * result.matrix.c) *
        transform.scale.x * transform.scale.y;
    result.winding += (handedness < 0 ? -1.0 : 1.0) * transform.rotation * pi / 180;
  }
  return result;
}
struct MotionTarget { Point position; double angle{}; bool jump{}; };
MotionTarget motion_target(const CollisionBody& body, double start, double first, double last) {
  const auto sampled = sample_motion(body, first, last);
  auto initial = body.initial; initial.tx = initial.ty = 0;
  const auto inverted = inverse(initial);
  if (!inverted) throw std::runtime_error("Kinematic initial transform is singular");
  auto current = sampled.matrix; current.tx = current.ty = 0;
  const auto rotation = compose(current, *inverted);
  if (std::abs(rotation.a*rotation.a+rotation.b*rotation.b-1) > 1e-7 ||
      std::abs(rotation.c+rotation.b) > 1e-7 || std::abs(rotation.d-rotation.a) > 1e-7)
    throw std::runtime_error("Kinematic hierarchy changes collider scale or shear; use a rigid parent transform");
  double angle = std::atan2(rotation.b, rotation.a);
  // Matrix angles lose full turns; authored rotation channels retain them.
  const double winding = sampled.winding - sample_motion(body, start, start).winding;
  angle += 2*pi*std::round((winding-angle)/(2*pi));
  return {{sampled.matrix.tx,sampled.matrix.ty}, angle, sampled.jump};
}

std::size_t physics_track_bytes(const AnimationTrack& track) {
  std::size_t bytes=sizeof(AnimationTrack)+track.keys.capacity()*sizeof(AnimationKey)+
      track.property.capacity()+track.owner.text().capacity()+track.id.text().capacity();
  for(const auto& key:track.keys) {
    bytes+=key.id.text().capacity();
    if(const auto* text=std::get_if<std::string>(&key.value))bytes+=text->capacity();
  }
  return bytes;
}
std::size_t physics_track_bytes(const std::optional<AnimationTrack>& track) {
  return track?physics_track_bytes(*track):0;
}
