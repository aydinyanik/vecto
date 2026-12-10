#include "vecto/color/icc.hpp"

#include <lcms2.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <list>
#include <mutex>
#include <string>
#include <stdexcept>
#include <unordered_map>
#include <vector>
#include <utility>

namespace vecto::color::icc {
namespace {
struct Context final {
  cmsContext id{cmsCreateContext(nullptr, nullptr)};
  Context() {
    if (!id) throw std::runtime_error("ICC engine context could not be created");
    // Errors surface as null handles and adapter exceptions, never as stderr text.
    cmsSetLogErrorHandlerTHR(id, [](cmsContext, cmsUInt32Number, const char*) {});
  }
  ~Context() { if (id) cmsDeleteContext(id); }
  Context(const Context&) = delete;
  Context& operator=(const Context&) = delete;
};
struct Handle final {
  cmsHPROFILE profile{};
  explicit Handle(cmsHPROFILE value) : profile(value) {}
  ~Handle() { if (profile) cmsCloseProfile(profile); }
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
};

cmsHPROFILE open(cmsContext context, std::span<const std::uint8_t> bytes) {
  return cmsOpenProfileFromMemTHR(context, bytes.data(), static_cast<cmsUInt32Number>(bytes.size()));
}
// Vecto working space: linear sRGB primaries, D65 white, gamma 1.0. LittleCMS
// passes negative and above-one values through a unit gamma, so wide-gamut
// sources keep negative components instead of clipping to sRGB.
cmsHPROFILE working_profile(cmsContext context) {
  const cmsCIExyY white{.3127, .3290, 1};
  const cmsCIExyYTRIPLE primaries{{.64, .33, 1}, {.30, .60, 1}, {.15, .06, 1}};
  cmsToneCurve* linear = cmsBuildGamma(context, 1.0);
  cmsToneCurve* curves[3]{linear, linear, linear};
  auto* result = cmsCreateRGBProfileTHR(context, &white, &primaries, curves);
  cmsFreeToneCurve(linear);
  return result;
}
bool any_tag(cmsHPROFILE profile, std::initializer_list<cmsTagSignature> tags) {
  return std::ranges::any_of(tags, [&](cmsTagSignature tag) { return cmsIsTag(profile, tag) != 0; });
}
ProfileInfo inspect_open(std::span<const std::uint8_t> bytes, cmsHPROFILE profile) {
  ProfileInfo info;
  info.sha256 = sha256_hex(bytes);
  info.version_major = bytes[8];
  info.version_minor = static_cast<std::uint8_t>(bytes[9] >> 4);
  if (info.version_major != 2 && info.version_major != 4)
    throw std::runtime_error("ICC v" + std::to_string(info.version_major) +
                             " profiles are unsupported; v2 and v4 are supported");
  switch (cmsGetDeviceClass(profile)) {
    case cmsSigInputClass: info.profile_class = ProfileClass::input; break;
    case cmsSigDisplayClass: info.profile_class = ProfileClass::display; break;
    case cmsSigOutputClass: info.profile_class = ProfileClass::output; break;
    case cmsSigColorSpaceClass: info.profile_class = ProfileClass::color_space; break;
    case cmsSigAbstractClass: info.profile_class = ProfileClass::abstract; break;
    case cmsSigLinkClass: info.profile_class = ProfileClass::device_link; break;
    case cmsSigNamedColorClass: info.profile_class = ProfileClass::named_color; break;
    default: break;
  }
  switch (cmsGetColorSpace(profile)) {
    case cmsSigRgbData: info.color_model = ColorModel::rgb; break;
    case cmsSigGrayData: info.color_model = ColorModel::gray; break;
    case cmsSigCmykData: info.color_model = ColorModel::cmyk; break;
    case cmsSigLabData: info.color_model = ColorModel::lab; break;
    case cmsSigXYZData: info.color_model = ColorModel::xyz; break;
    default: break;
  }
  const auto pcs = cmsGetPCS(profile);
  if (pcs != cmsSigXYZData && pcs != cmsSigLabData)
    throw std::runtime_error("ICC profile connection space must be XYZ or Lab");
  info.pcs = pcs == cmsSigLabData ? Pcs::lab : Pcs::xyz;
  info.matrix_trc = cmsIsMatrixShaper(profile) != 0;
  info.lut_to_pcs = any_tag(profile, {cmsSigAToB0Tag, cmsSigAToB1Tag, cmsSigAToB2Tag,
                                      cmsSigDToB0Tag, cmsSigDToB1Tag, cmsSigDToB2Tag});
  info.lut_from_pcs = any_tag(profile, {cmsSigBToA0Tag, cmsSigBToA1Tag, cmsSigBToA2Tag,
                                        cmsSigBToD0Tag, cmsSigBToD1Tag, cmsSigBToD2Tag});
  std::array<char, 256> text{};
  if (cmsGetProfileInfoUTF8(profile, cmsInfoDescription, "en", "US", text.data(),
                            static_cast<cmsUInt32Number>(text.size())) > 0)
    info.description.assign(text.data());
  if (info.description.empty()) info.description = "Untitled ICC profile";
  const bool rgb = info.color_model == ColorModel::rgb;
  const auto cls = info.profile_class;
  info.rgb_source = rgb && (cls == ProfileClass::input || cls == ProfileClass::display ||
                            cls == ProfileClass::output || cls == ProfileClass::color_space) &&
      (info.lut_to_pcs || info.matrix_trc);
  info.rgb_destination = rgb && (cls == ProfileClass::display || cls == ProfileClass::output ||
                                 cls == ProfileClass::color_space) && (info.lut_from_pcs || info.matrix_trc);
  const bool cmyk = info.color_model == ColorModel::cmyk;
  info.cmyk_source = cmyk && (cls == ProfileClass::input || cls == ProfileClass::display ||
                              cls == ProfileClass::output || cls == ProfileClass::color_space) && info.lut_to_pcs;
  info.cmyk_destination = cmyk && (cls == ProfileClass::display || cls == ProfileClass::output ||
                                   cls == ProfileClass::color_space) && info.lut_from_pcs;
  if (!info.rgb_source && !info.rgb_destination && !info.cmyk_source && !info.cmyk_destination)
    info.unsupported_reason = !rgb && !cmyk ? "Only RGB and CMYK ICC profiles are supported in this release" :
        rgb ? "RGB profile has no usable matrix/TRC or LUT transform for its class" :
        "CMYK profile has no usable A2B or B2A LUT for its class";
  const bool device = rgb || info.color_model == ColorModel::cmyk || info.color_model == ColorModel::gray;
  const bool output_class = cls == ProfileClass::output || cls == ProfileClass::display ||
                            cls == ProfileClass::color_space;
  info.proof_target = device && output_class && ((info.lut_to_pcs && info.lut_from_pcs) || info.matrix_trc);
  if (!info.proof_target)
    info.proof_unsupported_reason = !device ? "Proof profiles must be CMYK, RGB or gray device profiles" :
        !output_class ? "Proof profiles must be output, display or color-space profiles" :
        "Proof profile needs A2B and B2A LUTs (or matrix/TRC) to simulate the print";
  return info;
}
cmsUInt32Number engine_intent(RenderingIntent intent) {
  switch (intent) {
    case RenderingIntent::perceptual: return INTENT_PERCEPTUAL;
    case RenderingIntent::saturation: return INTENT_SATURATION;
    case RenderingIntent::absolute_colorimetric: return INTENT_ABSOLUTE_COLORIMETRIC;
    case RenderingIntent::relative_colorimetric: break;
  }
  return INTENT_RELATIVE_COLORIMETRIC;
}
}  // namespace

ProfileInfo inspect(std::span<const std::uint8_t> bytes) {
  if (bytes.size() < 132 || bytes.size() > kMaxProfileBytes)
    throw std::runtime_error("ICC profile is truncated or larger than 4 MiB");
  const auto declared = std::uint32_t(bytes[0]) << 24 | std::uint32_t(bytes[1]) << 16 |
      std::uint32_t(bytes[2]) << 8 | bytes[3];
  if (declared < 132 || declared > bytes.size() || bytes[36] != 'a' || bytes[37] != 'c' ||
      bytes[38] != 's' || bytes[39] != 'p')
    throw std::runtime_error("File is not a valid ICC profile");
  Context context;
  Handle profile(open(context.id, bytes));
  if (!profile.profile) throw std::runtime_error("ICC profile is malformed");
  return inspect_open(bytes, profile.profile);
}

std::shared_ptr<const Profile> load(std::vector<std::uint8_t> bytes) {
  auto info = inspect(bytes);
  return std::make_shared<const Profile>(Profile{std::move(bytes), std::move(info)});
}

std::string TransformRequest::key() const {
  const auto identity = [](const Endpoint& endpoint) {
    return endpoint.profile ? "icc:" + endpoint.profile->info.sha256 : std::string("working:linear-srgb-d65");
  };
  auto result = std::string(kProcessorVersion) + '|' + identity(source) + '>' + identity(destination) +
      "|intent=" + std::to_string(static_cast<int>(intent)) + "|bpc=" + (black_point_compensation ? "1" : "0");
  if (proof.printer)
    result += "|proof=icc:" + proof.printer->info.sha256 + (proof.simulate_paper ? "|paper" : "") +
        (proof.simulate_ink ? "|ink" : "");
  return result;
}

struct Transform::Impl final {
  Context context;
  cmsHTRANSFORM transform{};
  // Proof only: source -> gamma-2.2 BT.2020, and the transform owning the gamut check.
  cmsHTRANSFORM gamut_encode{}, gamut_owner{};
  const cmsPipeline* gamut{};
  enum class Route : std::uint8_t { rgb, cmyk_to_rgb, rgb_to_cmyk } route{Route::rgb};
  std::string key;
  ~Impl() {
    for (auto* handle : {transform, gamut_encode, gamut_owner}) if (handle) cmsDeleteTransform(handle);
  }
};
Transform::Transform(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Transform::~Transform() = default;
const std::string& Transform::key() const noexcept { return impl_->key; }
bool Transform::proof() const noexcept { return impl_->gamut != nullptr; }

void Transform::gamut_check(std::span<const Pixel> straight, std::span<std::uint8_t> out_of_gamut) const {
  if (!impl_->gamut) throw std::runtime_error("Gamut check requires a proof transform");
  if (out_of_gamut.size() != straight.size()) throw std::invalid_argument("Gamut check output size mismatch");
  std::vector<float> encoded(straight.size() * 3);
  std::vector<float> rgb(straight.size() * 3);
  for (std::size_t i = 0; i < straight.size(); ++i)
    for (int c = 0; c < 3; ++c) {
      if (!std::isfinite(straight[i][c])) throw std::runtime_error("ICC gamut check input is nonfinite");
      rgb[i * 3 + c] = straight[i][c];
    }
  cmsDoTransform(impl_->gamut_encode, rgb.data(), encoded.data(), static_cast<cmsUInt32Number>(straight.size()));
  for (std::size_t i = 0; i < straight.size(); ++i) {
    float measure = 0;  // LittleCMS: dE beyond its threshold; > 0 is out of gamut.
    cmsPipelineEvalFloat(&encoded[i * 3], &measure, impl_->gamut);
    out_of_gamut[i] = measure > 0 ? 1 : 0;
  }
}

void Transform::apply(std::span<Pixel> pixels, bool premultiplied) const {
  if (impl_->route != Impl::Route::rgb) throw std::runtime_error("CMYK ICC transforms take ink samples");
  if (pixels.empty()) return;
  for (const auto& pixel : pixels) {
    for (float value : pixel) if (!std::isfinite(value)) throw std::runtime_error("ICC transform input is nonfinite");
    if (pixel[3] < 0 || pixel[3] > 1) throw std::runtime_error("ICC transform alpha is outside [0,1]");
  }
  if (premultiplied) for (auto& pixel : pixels)
    for (int c = 0; c < 3; ++c) pixel[c] = pixel[3] > 0 ? pixel[c] / pixel[3] : 0;
  // RGBA float with the alpha extra channel copied: alpha never enters the CMM.
  cmsDoTransform(impl_->transform, pixels.data(), pixels.data(), static_cast<cmsUInt32Number>(pixels.size()));
  for (auto& pixel : pixels) {
    if (pixel[3] == 0) { pixel = {}; continue; }
    for (int c = 0; c < 3; ++c) {
      if (!std::isfinite(pixel[c])) throw std::runtime_error("ICC transform produced a nonfinite value");
      if (premultiplied) pixel[c] *= pixel[3];
    }
  }
}

// LittleCMS float CMYK is 0..100 (percent ink); the adapter boundary is [0,1].
void Transform::cmyk_to_rgb(std::span<const float> cmyk, std::span<Pixel> straight) const {
  if (impl_->route != Impl::Route::cmyk_to_rgb) throw std::runtime_error("ICC transform is not a CMYK source route");
  if (cmyk.size() != straight.size() * 4) throw std::invalid_argument("CMYK sample count mismatch");
  if (straight.empty()) return;
  std::vector<float> ink(cmyk.size()), rgb(straight.size() * 3);
  for (std::size_t i = 0; i < cmyk.size(); ++i) {
    if (!std::isfinite(cmyk[i])) throw std::runtime_error("ICC transform input is nonfinite");
    ink[i] = std::clamp(cmyk[i], 0.F, 1.F) * 100.F;
  }
  cmsDoTransform(impl_->transform, ink.data(), rgb.data(), static_cast<cmsUInt32Number>(straight.size()));
  for (std::size_t i = 0; i < straight.size(); ++i)
    for (int c = 0; c < 3; ++c) {
      if (!std::isfinite(rgb[i * 3 + c])) throw std::runtime_error("ICC transform produced a nonfinite value");
      straight[i][c] = rgb[i * 3 + c];
    }
}
void Transform::rgb_to_cmyk(std::span<const Pixel> straight, std::span<float> cmyk) const {
  if (impl_->route != Impl::Route::rgb_to_cmyk) throw std::runtime_error("ICC transform is not a CMYK destination route");
  if (cmyk.size() != straight.size() * 4) throw std::invalid_argument("CMYK sample count mismatch");
  if (straight.empty()) return;
  std::vector<float> rgb(straight.size() * 3);
  for (std::size_t i = 0; i < straight.size(); ++i)
    for (int c = 0; c < 3; ++c) {
      if (!std::isfinite(straight[i][c])) throw std::runtime_error("ICC transform input is nonfinite");
      rgb[i * 3 + c] = straight[i][c];
    }
  cmsDoTransform(impl_->transform, rgb.data(), cmyk.data(), static_cast<cmsUInt32Number>(straight.size()));
  for (auto& value : cmyk) {
    if (!std::isfinite(value)) throw std::runtime_error("ICC transform produced a nonfinite value");
    value = std::clamp(value / 100.F, 0.F, 1.F);
  }
}

namespace {
// Printer chain [source, printer, printer, destination] as cmsCreateProofingTransform
// builds it, except that the printer-to-destination stage carries BPC unless ink or
// paper is simulated (LittleCMS's own proofing never applies BPC there).
void compile_proof(Transform::Impl& impl, const TransformRequest& request, cmsHPROFILE source,
                   cmsHPROFILE destination, cmsUInt32Number flags) {
  const auto context = impl.context.id;
  const auto& proof = request.proof;
  Handle printer(open(context, proof.printer->bytes));
  // Gamut-check sampling space: BT.2020 primaries, D65, gamma 2.2 (see gamut_check).
  const cmsCIExyY white{.3127, .3290, 1};
  const cmsCIExyYTRIPLE bt2020{{.708, .292, 1}, {.170, .797, 1}, {.131, .046, 1}};
  cmsToneCurve* gamma = cmsBuildGamma(context, 2.2);
  cmsToneCurve* curves[3]{gamma, gamma, gamma};
  Handle wide(cmsCreateRGBProfileTHR(context, &white, &bt2020, curves));
  cmsFreeToneCurve(gamma);
  if (!printer.profile || !wide.profile) throw std::runtime_error("ICC proof profile could not be opened");
  const auto intent = engine_intent(request.intent);
  const cmsBool bpc = request.black_point_compensation ? TRUE : FALSE;
  const cmsBool display_bpc = proof.simulate_paper || proof.simulate_ink ? FALSE : TRUE;
  cmsBool stage_bpc[4]{bpc, bpc, FALSE, display_bpc};
  cmsUInt32Number intents[4]{intent, intent, INTENT_RELATIVE_COLORIMETRIC,
      cmsUInt32Number(proof.simulate_paper ? INTENT_ABSOLUTE_COLORIMETRIC : INTENT_RELATIVE_COLORIMETRIC)};
  const cmsFloat64Number state = cmsSetAdaptationStateTHR(context, -1);
  cmsFloat64Number adaptation[4]{state, state, state, state};
  cmsHPROFILE chain[4]{source, printer.profile, printer.profile, destination};
  impl.transform = cmsCreateExtendedTransform(context, 4, chain, stage_bpc, intents, adaptation, nullptr, 0,
                                              TYPE_RGBA_FLT, TYPE_RGBA_FLT, flags);
  impl.gamut_encode = cmsCreateTransformTHR(context, source, TYPE_RGB_FLT, wide.profile, TYPE_RGB_FLT,
                                            INTENT_RELATIVE_COLORIMETRIC, cmsFLAGS_NOCACHE);
  cmsHPROFILE gamut_chain[4]{wide.profile, printer.profile, printer.profile, destination};
  impl.gamut_owner = cmsCreateExtendedTransform(context, 4, gamut_chain, stage_bpc, intents, adaptation,
      printer.profile, 1, TYPE_RGB_FLT, TYPE_RGB_FLT, cmsFLAGS_NOCACHE | cmsFLAGS_GAMUTCHECK);
  impl.gamut = impl.gamut_owner ? cmsGetTransformGamutCheckPipeline(impl.gamut_owner) : nullptr;
  if (!impl.gamut_encode || !impl.gamut) throw std::runtime_error("ICC proof gamut check could not be compiled");
}
}  // namespace

std::shared_ptr<const Transform> compile(const TransformRequest& request) {
  const auto& from = request.source.profile;
  const auto& to = request.destination.profile;
  const bool cmyk_in = from && from->info.color_model == ColorModel::cmyk;
  const bool cmyk_out = to && to->info.color_model == ColorModel::cmyk;
  if (from && !(cmyk_in ? from->info.cmyk_source : from->info.rgb_source))
    throw std::runtime_error(cmyk_in ? "ICC source profile is not a supported CMYK input profile" :
                             "ICC source profile is not a supported RGB input profile");
  if (to && !(cmyk_out ? to->info.cmyk_destination : to->info.rgb_destination))
    throw std::runtime_error(cmyk_out ? "ICC destination profile is not a supported CMYK output profile" :
                             "ICC destination profile is not a supported RGB output profile");
  const auto& printer = request.proof.printer;
  if (printer && !printer->info.proof_target)
    throw std::runtime_error("ICC proof profile is unsupported: " + printer->info.proof_unsupported_reason);
  if ((cmyk_in || cmyk_out) && (printer || (cmyk_in && cmyk_out)))
    throw std::runtime_error("CMYK ICC routes convert between CMYK and RGB only, without a proof");
  auto impl = std::make_unique<Transform::Impl>();
  const auto context = impl->context.id;
  const auto endpoint = [&](const Endpoint& value) {
    return value.profile ? open(context, value.profile->bytes) : working_profile(context);
  };
  Handle source(endpoint(request.source)), destination(endpoint(request.destination));
  if (!source.profile || !destination.profile) throw std::runtime_error("ICC transform endpoint could not be opened");
  const cmsUInt32Number flags = cmsFLAGS_NOCACHE | (cmyk_in || cmyk_out ? 0 : cmsFLAGS_COPY_ALPHA) |
      (request.black_point_compensation ? cmsFLAGS_BLACKPOINTCOMPENSATION : 0);
  if (cmyk_in || cmyk_out) {
    // Ink samples carry no alpha: the caller owns coverage on either side.
    impl->route = cmyk_in ? Transform::Impl::Route::cmyk_to_rgb : Transform::Impl::Route::rgb_to_cmyk;
    impl->transform = cmsCreateTransformTHR(context, source.profile, cmyk_in ? TYPE_CMYK_FLT : TYPE_RGB_FLT,
        destination.profile, cmyk_out ? TYPE_CMYK_FLT : TYPE_RGB_FLT, engine_intent(request.intent), flags);
  } else if (printer) {
    compile_proof(*impl, request, source.profile, destination.profile, flags);
  } else {
    impl->transform = cmsCreateTransformTHR(context, source.profile, TYPE_RGBA_FLT, destination.profile,
                                            TYPE_RGBA_FLT, engine_intent(request.intent), flags);
  }
  if (!impl->transform) throw std::runtime_error("ICC transform could not be compiled for this intent");
  impl->key = request.key();
  return std::make_shared<const Transform>(std::move(impl));
}

struct TransformCache::State final {
  std::size_t capacity;
  mutable std::mutex mutex;
  std::list<std::pair<std::string, std::shared_ptr<const Transform>>> order;  // Front is most recent.
  std::unordered_map<std::string, decltype(order)::iterator> index;
  std::size_t hits{}, misses{};
};
TransformCache::TransformCache(std::size_t capacity) : state_(std::make_unique<State>()) {
  state_->capacity = std::max<std::size_t>(1, capacity);
}
TransformCache::~TransformCache() = default;
std::shared_ptr<const Transform> TransformCache::get(const TransformRequest& request) {
  const auto key = request.key();
  {
    std::lock_guard lock(state_->mutex);
    if (const auto found = state_->index.find(key); found != state_->index.end()) {
      ++state_->hits;
      state_->order.splice(state_->order.begin(), state_->order, found->second);
      return found->second->second;
    }
    ++state_->misses;
  }
  auto compiled = compile(request);
  std::lock_guard lock(state_->mutex);
  if (const auto found = state_->index.find(key); found != state_->index.end()) return found->second->second;
  state_->order.emplace_front(key, compiled);
  state_->index.emplace(key, state_->order.begin());
  while (state_->order.size() > state_->capacity) {
    state_->index.erase(state_->order.back().first);
    state_->order.pop_back();
  }
  return compiled;
}
TransformCache::Stats TransformCache::stats() const {
  std::lock_guard lock(state_->mutex);
  return {state_->order.size(), state_->capacity, state_->hits, state_->misses};
}
TransformCache& shared_transform_cache() {
  static TransformCache cache(16);
  return cache;
}
}  // namespace vecto::color::icc
