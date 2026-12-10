#include "vecto/core/morphology.hpp"
#include "vecto/core/document_value_types.hpp"

namespace vecto::core {
std::vector<SplineProfilePoint> default_morphology_profile() {
  return {{make_uuid_v7(), 0., 1., {}, {1./3, -1./3}},
          {make_uuid_v7(), 1., 0., {-1./3, 1./3}, {}}};
}
std::string morphology_profile_field(const Uuid& point, std::string_view field) {
  return "morphology.profile.point." + point.text() + "." + std::string(field);
}
} // namespace vecto::core
