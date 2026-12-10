#pragma once
#include <iosfwd>
namespace vecto::core {
struct Json;
struct Particle3DIntent;
[[nodiscard]] bool read_particle_look_life(const Json&, Particle3DIntent&);
void write_particle_look_life(std::ostream&, const Particle3DIntent&);
}
