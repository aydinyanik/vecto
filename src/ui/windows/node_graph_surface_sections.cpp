#include "node_graph_surface_sections.hpp"

#include "vecto/core/graph_shader.hpp"

#include <array>

namespace vecto::ui::windows {
namespace {
using namespace core;

constexpr std::array<std::string_view, 5> kMain{kShaderBaseColor, kShaderMetallic, kShaderRoughness,
                                               kShaderDiffuseRoughness, kShaderIor};
constexpr std::array<std::string_view, 2> kSpecular{kShaderSpecular, kShaderSpecularColor};
constexpr std::array<std::string_view, 3> kAlpha{kShaderAlphaMode, kShaderOpacity, kShaderAlphaCutoff};
constexpr std::array<std::string_view, 2> kSubsurface{kShaderSubsurface, kShaderSubsurfaceRadius};
constexpr std::array<std::string_view, 3> kTransmission{kShaderTransmission, kShaderTransmissionColor,
                                                       kShaderTransmissionDepth};
constexpr std::array<std::string_view, 5> kCoat{kShaderCoat, kShaderCoatColor, kShaderCoatRoughness, kShaderCoatIor,
                                               kShaderCoatDarkening};
constexpr std::array<std::string_view, 3> kThinFilm{kShaderThinFilm, kShaderThinFilmThickness, kShaderThinFilmIor};
constexpr std::array<std::string_view, 2> kEmission{kShaderEmission, kShaderEmissionStrength};
constexpr std::array<std::string_view, 2> kOcclusion{kShaderOcclusion, kShaderOcclusionStrength};
constexpr std::array<std::string_view, 3> kDisplacement{kShaderDisplacement, kShaderDisplacementScale,
                                                        kShaderDisplacementMidlevel};
constexpr std::array<std::string_view, 2> kSettings{kShaderDoubleSided, kShaderUnlit};
constexpr std::array<std::string_view, 2> kShadowCatcher{kShaderShadowCatcher, kShaderShadowsOnTransparent};

constexpr std::array<NodeGraphSurfaceSection, 12> kSections{{
    {{}, {}, kMain},
    {"Specular", "shader_graph.surface.section.specular", kSpecular},
    {"Alpha", "shader_graph.surface.section.alpha", kAlpha},
    {"Subsurface", "shader_graph.surface.section.subsurface", kSubsurface},
    {"Transmission", "shader_graph.surface.section.transmission", kTransmission},
    {"Coat", "shader_graph.surface.section.coat", kCoat},
    {"Thin Film", "shader_graph.surface.section.thin_film", kThinFilm},
    {"Emission", "shader_graph.surface.section.emission", kEmission},
    {"Occlusion", "shader_graph.surface.section.occlusion", kOcclusion},
    {"Displacement", "shader_graph.surface.section.displacement", kDisplacement},
    {"Settings", "shader_graph.surface.section.settings", kSettings},
    {"Shadow Catcher", "shader_graph.surface.section.shadow_catcher", kShadowCatcher},
}};
}  // namespace

std::span<const NodeGraphSurfaceSection> node_graph_surface_sections() {
  return kSections;
}
}  // namespace vecto::ui::windows
