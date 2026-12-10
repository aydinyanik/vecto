#include "vecto/color/ocio_transform.hpp"
#include "bundled_color_config.hpp"
#include <OpenColorIO/OpenColorIO.h>
#include <sstream>
#include <stdexcept>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <locale>

namespace vecto::color {
namespace ocio = OCIO_NAMESPACE;
namespace {
ocio::ConstConfigRcPtr config_for(const std::string& path) {
  if (!path.empty()) {
    auto config = ocio::Config::CreateFromFile(path.c_str());
    config->validate();
    return config;
  }
  std::istringstream stream(detail::bundled_config);
  auto config = ocio::Config::CreateFromStream(stream);
  config->validate();
  return config;
}
ocio::ConstProcessorRcPtr make_processor(const ocio::ConstConfigRcPtr& config,
    core::EffectType type, const core::OcioEffectSettings& s) {
  // Config defaults are explicit. Do not load ambient environment variables.
  auto context = ocio::Context::Create();
  context->setSearchPath(config->getSearchPath()); context->setWorkingDir(config->getWorkingDir());
  for (int i=0; i<config->getNumEnvironmentVars(); ++i) {
    const auto name=config->getEnvironmentVarNameByIndex(i);
    context->setStringVar(name,config->getEnvironmentVarDefault(name));
  }
  const auto direction = s.inverse ? ocio::TRANSFORM_DIR_INVERSE : ocio::TRANSFORM_DIR_FORWARD;
  ocio::TransformRcPtr transform;
  switch (type) {
    case core::EffectType::ocio_color_space: {
      auto t = ocio::ColorSpaceTransform::Create();
      t->setSrc(s.source.c_str()); t->setDst(s.destination.c_str()); transform = t; break;
    }
    case core::EffectType::ocio_file: {
      if (s.file.empty()) throw std::runtime_error("Choose an OCIO LUT file");
      auto t = ocio::FileTransform::Create(); t->setSrc(s.file.c_str());
      t->setInterpolation(s.tetrahedral ? ocio::INTERP_TETRAHEDRAL : ocio::INTERP_LINEAR);
      transform = t; break;
    }
    case core::EffectType::ocio_look: {
      if (!s.named_transform.empty()) {
        auto named = config->getNamedTransform(s.named_transform.c_str());
        if (!named) throw std::runtime_error("Named transform is missing from the OCIO configuration");
        auto t = named->getTransform(direction);
        if (!t && s.inverse) {
          auto forward=named->getTransform(ocio::TRANSFORM_DIR_FORWARD);
          if (forward) return config->getProcessor(context,forward,ocio::TRANSFORM_DIR_INVERSE);
        }
        if (!t) throw std::runtime_error("Named transform does not define the requested direction");
        return config->getProcessor(context, t, ocio::TRANSFORM_DIR_FORWARD);
      }
      if (s.look.empty()) throw std::runtime_error("Choose an OCIO look or named transform");
      auto t = ocio::LookTransform::Create(); t->setSrc(s.source.c_str());
      t->setDst(s.destination.c_str()); t->setLooks(s.look.c_str()); transform = t; break;
    }
    case core::EffectType::ocio_display: {
      if (s.display.empty() || s.view.empty()) throw std::runtime_error("Choose an OCIO display and view");
      auto t = ocio::DisplayViewTransform::Create(); t->setSrc(s.source.c_str());
      t->setDisplay(s.display.c_str()); t->setView(s.view.c_str()); transform = t; break;
    }
    case core::EffectType::ocio_cdl: {
      auto t = ocio::CDLTransform::Create();
      const double slope[]{s.slope_red,s.slope_green,s.slope_blue};
      const double offset[]{s.offset_red,s.offset_green,s.offset_blue};
      const double power[]{s.power_red,s.power_green,s.power_blue};
      t->setSlope(slope); t->setOffset(offset); t->setPower(power); t->setSat(s.saturation);
      t->setStyle(s.cdl_no_clamp ? ocio::CDL_NO_CLAMP : ocio::CDL_ASC); transform = t; break;
    }
    default: throw std::invalid_argument("Not an OCIO effect");
  }
  transform->validate();
  return config->getProcessor(context, transform, direction);
}
OcioShader extract(const ocio::ConstProcessorRcPtr& processor) {
  auto descriptor = ocio::GpuShaderDesc::CreateShaderDesc();
  descriptor->setLanguage(ocio::GPU_LANGUAGE_GLSL_4_0);
  descriptor->setFunctionName("vecto_transform"); descriptor->setResourcePrefix("vecto_fx_");
  descriptor->setAllowTexture1D(false); descriptor->setTextureMaxWidth(4096);
  processor->getOptimizedGPUProcessor(ocio::OPTIMIZATION_LOSSLESS)->extractGpuShaderInfo(descriptor);
  if (descriptor->getNumUniforms()) throw std::runtime_error("Unexpected dynamic OCIO uniform");
  OcioShader result{descriptor->getShaderText(), processor->getCacheID(), {}};
  std::uint64_t pixels=0;
  for (unsigned i = 0; i < descriptor->getNumTextures(); ++i) {
    const char *name{}, *sampler{}; unsigned width{}, height{};
    ocio::GpuShaderCreator::TextureType channels;
    ocio::GpuShaderCreator::TextureDimensions dimensions;
    ocio::Interpolation interpolation;
    descriptor->getTexture(i, name, sampler, width, height, channels, dimensions, interpolation);
    const float* values{}; descriptor->getTextureValues(i, values);
    const unsigned count = channels == ocio::GpuShaderCreator::TEXTURE_RED_CHANNEL ? 1 : 3;
    pixels+=std::uint64_t(width)*height;
    if (!width || !height || pixels > 4194304)
      throw std::runtime_error("OCIO texture exceeds the resource budget");
    OcioTexture texture{sampler, width, height, 0, interpolation != ocio::INTERP_NEAREST, {}};
    texture.pixels.resize(std::size_t(width)*height);
    for (std::size_t j = 0; j < texture.pixels.size(); ++j)
      texture.pixels[j] = {values[j*count], values[j*count+(count == 1 ? 0 : 1)],
                          values[j*count+(count == 1 ? 0 : 2)], 1};
    result.textures.push_back(std::move(texture));
  }
  for (unsigned i = 0; i < descriptor->getNum3DTextures(); ++i) {
    const char *name{}, *sampler{}; unsigned edge{}; ocio::Interpolation interpolation;
    descriptor->get3DTexture(i, name, sampler, edge, interpolation);
    pixels+=std::uint64_t(edge)*edge*edge;
    if (!edge || edge > 128 || pixels > 4194304) throw std::runtime_error("OCIO 3D LUT exceeds the resource budget");
    const float* values{}; descriptor->get3DTextureValues(i, values);
    OcioTexture texture{sampler, edge*edge, edge, edge, interpolation != ocio::INTERP_NEAREST, {}};
    texture.pixels.resize(std::size_t(edge)*edge*edge);
    // OCIO GPU arrays have R fastest. Flatten Z slices horizontally.
    for (unsigned b = 0; b < edge; ++b) for (unsigned g = 0; g < edge; ++g)
      for (unsigned r = 0; r < edge; ++r) {
        const auto src = std::size_t((b*edge+g)*edge+r)*3;
        texture.pixels[std::size_t(g)*edge*edge+b*edge+r] = {values[src],values[src+1],values[src+2],1};
      }
    result.textures.push_back(std::move(texture));
  }
  return result;
}
} // namespace
OcioConfigInfo ocio_config_info(const std::string& path) {
  auto config = config_for(path); OcioConfigInfo info;
  for (int i=0; i<config->getNumColorSpaces(); ++i) info.spaces.emplace_back(config->getColorSpaceNameByIndex(i));
  for (int i=0; i<config->getNumLooks(); ++i) info.looks.emplace_back(config->getLookNameByIndex(i));
  for (int i=0; i<config->getNumNamedTransforms(); ++i) info.named.emplace_back(config->getNamedTransformNameByIndex(i));
  for (int i=0; i<config->getNumDisplays(); ++i) {
    const char* display = config->getDisplay(i); std::vector<std::string> views;
    for (int j=0; j<config->getNumViews(display); ++j) views.emplace_back(config->getView(display,j));
    info.displays.emplace_back(display,std::move(views));
  }
  return info;
}
core::OcioEffectPatch read_cdl(const std::string& path) {
  const auto transform=ocio::CDLTransform::CreateFromFile(path.c_str(),"");
  transform->validate();
  double slope[3],offset[3],power[3];
  transform->getSlope(slope);transform->getOffset(offset);transform->getPower(power);
  core::OcioEffectPatch patch;
  patch.slope_red=slope[0];patch.slope_green=slope[1];patch.slope_blue=slope[2];
  patch.offset_red=offset[0];patch.offset_green=offset[1];patch.offset_blue=offset[2];
  patch.power_red=power[0];patch.power_green=power[1];patch.power_blue=power[2];
  patch.saturation=transform->getSat();return patch;
}
void write_cdl(const std::string& path,const core::OcioEffectSettings& s) {
  // ASC .cc contains SOP/Sat values, not OCIO direction or no-clamp policy.
  const std::filesystem::path destination(std::u8string(path.begin(),path.end()));
  std::ofstream file(destination,std::ios::binary|std::ios::trunc);
  file.imbue(std::locale::classic());file<<std::setprecision(17);
  file<<"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ColorCorrection id=\"Vecto\">\n<SOPNode>\n<Slope>"
      <<s.slope_red<<' '<<s.slope_green<<' '<<s.slope_blue<<"</Slope>\n<Offset>"
      <<s.offset_red<<' '<<s.offset_green<<' '<<s.offset_blue<<"</Offset>\n<Power>"
      <<s.power_red<<' '<<s.power_green<<' '<<s.power_blue<<"</Power>\n</SOPNode>\n<SatNode><Saturation>"
      <<s.saturation<<"</Saturation></SatNode>\n</ColorCorrection>\n";
  file.close();if(!file)throw std::runtime_error("Unable to write ASC CDL file");
}
class OcioTransform::Impl final {
 public:
  Impl(core::EffectType type, const core::OcioEffectSettings& settings) {
    auto processor = make_processor(config_for(settings.config), type, settings);
    cpu = processor->getOptimizedCPUProcessor(ocio::BIT_DEPTH_F32, ocio::BIT_DEPTH_F32, ocio::OPTIMIZATION_LOSSLESS);
    gpu = extract(processor);
  }
  ocio::ConstCPUProcessorRcPtr cpu;
  OcioShader gpu;
};
OcioTransform::OcioTransform(core::EffectType type, const core::OcioEffectSettings& s) : impl_(std::make_unique<Impl>(type,s)) {}
OcioTransform::~OcioTransform() = default;
OcioTransform::OcioTransform(OcioTransform&&) noexcept = default;
OcioTransform& OcioTransform::operator=(OcioTransform&&) noexcept = default;
const OcioShader& OcioTransform::shader() const noexcept { return impl_->gpu; }
void OcioTransform::apply(std::span<std::array<float,4>> pixels) const {
  for (auto& p : pixels) impl_->cpu->applyRGB(p.data());
}
} // namespace vecto::color
