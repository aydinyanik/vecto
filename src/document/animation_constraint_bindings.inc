// Keys reject out-of-range constraint numbers; samples clamp them
// (constraint_authored_properties.inc).
bool valid_constraint_key(const Document& doc,const Uuid& owner,std::string_view property,const AnimationValue& value) noexcept {
  const auto* c=doc.physics.find_physics_constraint(owner);if(!c||!constraint_number(*c,property))return true;
  const auto* n=std::get_if<double>(&value);const auto [lo,hi]=constraint_range(property);
  return n&&std::isfinite(*n)&&*n>=lo&&*n<=hi;
}
