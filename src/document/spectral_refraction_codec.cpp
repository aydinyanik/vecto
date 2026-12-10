#include "spectral_refraction_codec.hpp"
#include "serialization_json_value.hpp"

namespace vecto::core {
bool read_spectral_light_structure(const Json& effect, SpectralRefractionSettings& settings,
    std::set<std::string>& identities) {
  const auto* lights = effect.member("spectral_lights");
  if (!lights || lights->kind != Json::Kind::array || lights->array.size() > kMaximumSpectralLights) return false;
  settings.lights.clear();
  settings.lights.reserve(lights->array.size());
  for (const auto& item : lights->array) {
    const auto* id = item.member("id");
    if (item.kind != Json::Kind::object || !id || id->kind != Json::Kind::string ||
        !is_uuid_v7(id->string) || !identities.insert(id->string).second) return false;
    settings.lights.push_back(SpectralLight{.id = Uuid{id->string}});
  }
  return true;
}
} // namespace vecto::core
