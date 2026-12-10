// A profile without descriptors, or one its owner does not carry: each point's
// fields as a profile point record writes them (authored_records.hpp).
void write_profile(std::ostream &stream,
                   const std::vector<SplineProfilePoint> &profile) {
  stream << '[';
  for (std::size_t index = 0; index < profile.size(); ++index) {
    if (index) stream << ',';
    const auto& point = profile[index];
    stream << "{\"id\":\"" << escaped(point.id.text()) << '"';
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) stream << ",\"" ID "\": " << decimal(point.MEMBER);
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    stream << ",\"tangents_linked\":" << (point.tangents_linked ? "true" : "false");
    stream << '}';
  }
  stream << ']';
}

// Opens a scalar noise object with its members; the caller writes the remap.
void write_noise_members(std::ostream &stream, const ScalarNoiseSettings &noise) {
  stream << '{';
  bool first = true;
  const auto field = [&](std::string_view name, auto value) {
    if (!first) stream << ',';
    first = false; stream << '"' << name << "\":";
    if constexpr (std::is_same_v<decltype(value), bool>) stream << (value ? "true" : "false");
    else stream << decimal(static_cast<double>(value));
  };
#define NOISE_FIELD(MEMBER,LOW,HIGH) field(#MEMBER,noise.MEMBER);
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
}
