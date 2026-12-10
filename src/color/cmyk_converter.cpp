#include "vecto/color/cmyk_converter.hpp"

#include <array>
#include <stdexcept>

namespace vecto::color {
namespace {
class IccCmykConverter final : public core::CmykConverter {
 public:
  explicit IccCmykConverter(const std::shared_ptr<const icc::Profile>& profile)
      : to_working_(icc::compile(request({profile}, {}))),
        to_ink_(icc::compile(request({}, {profile}))) {}

  [[nodiscard]] core::Color to_linear_srgb(core::Color cmyk) const noexcept override {
    const std::array<float, 4> ink{static_cast<float>(cmyk.red), static_cast<float>(cmyk.green),
                                   static_cast<float>(cmyk.blue), static_cast<float>(cmyk.black)};
    std::array<Pixel, 1> rgb{};
    try { to_working_->cmyk_to_rgb(ink, rgb); }
    catch (...) { return core::color_math::uncalibrated_cmyk_to_linear_srgb(cmyk); }  // Nonfinite ink.
    return {rgb[0][0], rgb[0][1], rgb[0][2], cmyk.alpha, core::ColorSpace::linear_srgb};
  }

  [[nodiscard]] core::Color to_cmyk(core::Color linear) const noexcept override {
    const std::array<Pixel, 1> rgb{{{static_cast<float>(linear.red), static_cast<float>(linear.green),
                                     static_cast<float>(linear.blue), 1.F}}};
    std::array<float, 4> ink{};
    try { to_ink_->rgb_to_cmyk(rgb, ink); }
    catch (...) { return core::color_math::uncalibrated_linear_srgb_to_cmyk(linear); }
    return core::cmyk_color(ink[0], ink[1], ink[2], ink[3], linear.alpha);
  }

 private:
  static icc::TransformRequest request(icc::Endpoint source, icc::Endpoint destination) {
    return {std::move(source), std::move(destination), icc::RenderingIntent::relative_colorimetric, true, {}};
  }
  std::shared_ptr<const icc::Transform> to_working_, to_ink_;
};
}  // namespace

std::shared_ptr<const core::CmykConverter> make_cmyk_converter(std::shared_ptr<const icc::Profile> profile) {
  if (!profile) throw std::runtime_error("CMYK converter requires a profile");
  if (!profile->info.cmyk_source || !profile->info.cmyk_destination)
    throw std::runtime_error("The document CMYK profile must convert both to and from CMYK");
  return std::make_shared<const IccCmykConverter>(profile);
}

core::CmykConverterFactory make_cmyk_converter_factory() {
  return [](const core::IccProfileResource& resource) -> std::shared_ptr<const core::CmykConverter> {
    try { return make_cmyk_converter(icc::load(resource.bytes)); }
    catch (const std::exception&) { return nullptr; }
  };
}

}  // namespace vecto::color
