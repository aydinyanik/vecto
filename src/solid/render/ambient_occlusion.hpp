#pragma once

namespace vecto::solid {
// Independent domain: AO never changes physical-path or coverage samples.
SOLID_DEVICE inline glm::vec3 ao_direction(glm::vec3 normal,const SobolSampleGroup& samples) {
  const auto u=samples.value(0),phi=6.28318530718f*samples.value(1);
  const auto tangent=glm::normalize(glm::cross(glm::abs(normal.z)<.999f ? glm::vec3(0,0,1) : glm::vec3(0,1,0),normal));
  return glm::sqrt(u)*(glm::cos(phi)*tangent+glm::sin(phi)*glm::cross(normal,tangent))+glm::sqrt(1-u)*normal;
}
}
