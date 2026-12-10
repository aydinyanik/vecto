#include "paint_pigment.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#elif defined(_M_ARM64) && !defined(__clang__)
#include <arm64_neon.h>
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

// x86-64 also has eight-lane AVX2 kernels, chosen at run time; the build itself
// targets SSE2. They use no FMA, so every lane rounds as in the four-lane ones.
#if defined(__x86_64__) || defined(_M_X64)
#define VECTO_PIGMENT_AVX2 1
#include <immintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#if defined(__GNUC__) || defined(__clang__)
#define VECTO_AVX2 __attribute__((target("avx2")))
#else
#define VECTO_AVX2
#endif
#endif

namespace vecto::core::paint_pigment {
namespace {

// Spectral.js reflectance bases and D65-weighted CIE 1931 matching functions,
// 380--750 nm at 10 nm intervals. Copyright (c) 2025 Ronald van Wijnen, MIT.
// Source: rvanwijnen/spectral.js, b5356024cb754d005ef5c5d4c276e29dbf7e3555.
// See licenses/spectral.js-MIT.txt. No JavaScript runtime dependency.
using Spectrum = std::array<float, 38>;
constexpr std::array<Spectrum, 7> kBases{{
  {1.001160727F,1.001160652F,1.001160319F,1.001158673F,1.001152598F,1.001132525F,1.001085007F,1.000996879F,
   1.000865252F,1.000696290F,1.000504961F,1.000308082F,1.000119666F,.999952766F,.999821837F,.999738610F,
   .999709552F,.999731930F,.999799436F,.999900330F,1.000020407F,1.000144788F,1.000259979F,1.000355797F,
   1.000427538F,1.000476233F,1.000507210F,1.000525192F,1.000535096F,1.000540221F,1.000542728F,1.000543896F,
   1.000544482F,1.000544770F,1.000544899F,1.000544963F,1.000544989F,1.000544997F},
  {.970585001F,.970592498F,.970625349F,.970786806F,.971368673F,.973163231F,.976740223F,.981587605F,
   .986280266F,.989949148F,.992492702F,.994145680F,.995183975F,.995756750F,.995912818F,.995606158F,
   .994597601F,.992215715F,.986236453F,.967943337F,.891285004F,.536202478F,.154108119F,.057457509F,
   .031534987F,.022263392F,.018202284F,.016299056F,.015365624F,.014911157F,.014695434F,.014596415F,
   .014547016F,.014522877F,.014512034F,.014506694F,.014504451F,.014503801F},
  {.990673557F,.990671525F,.990662582F,.990618108F,.990451481F,.989871081F,.988286609F,.984290693F,
   .973934906F,.941817838F,.817390326F,.432472805F,.138453978F,.053734722F,.029217500F,.021313652F,
   .020134953F,.024132310F,.037223615F,.076050655F,.205375472F,.541268903F,.815841685F,.912817704F,
   .946339830F,.959927696F,.966260595F,.969325970F,.970854537F,.971605067F,.971962770F,.972127272F,
   .972209418F,.972249578F,.972267622F,.972276509F,.972280243F,.972281325F},
  {.021052337F,.021056463F,.021074618F,.021164906F,.021502796F,.022673880F,.025823565F,.033487939F,
   .051906966F,.100749015F,.239129900F,.534804312F,.797807579F,.911449894F,.953797963F,.971241615F,
   .979303124F,.983380120F,.985461247F,.986435047F,.986738251F,.986617882F,.986277777F,.985860592F,
   .985474928F,.985176935F,.984971574F,.984846303F,.984775352F,.984738067F,.984719648F,.984711023F,
   .984706683F,.984704554F,.984703596F,.984703124F,.984702926F,.984702868F},
  {.031560574F,.031552072F,.031514822F,.031331804F,.030672986F,.028648048F,.024645041F,.019296075F,
   .014206661F,.010294261F,.007619146F,.005898041F,.004823325F,.004229875F,.004059917F,.004353370F,
   .005343443F,.007691720F,.013596980F,.031697544F,.107861196F,.463812603F,.847055405F,.943185409F,
   .968862151F,.978030667F,.982043644F,.983923624F,.984845484F,.985294276F,.985507295F,.985605072F,
   .985653850F,.985677685F,.985688392F,.985693665F,.985695880F,.985696521F},
  {.009556075F,.009558158F,.009567325F,.009612913F,.009783709F,.010378623F,.012002645F,.016097772F,
   .026706190F,.059555544F,.186039827F,.570579820F,.861467768F,.945879090F,.970465486F,.978413630F,
   .979589031F,.975533537F,.962288755F,.923121575F,.793434019F,.459270136F,.185574104F,.088177496F,
   .054363023F,.040628845F,.034221520F,.031118579F,.029570890F,.028810874F,.028448627F,.028282030F,
   .028198838F,.028158166F,.028139891F,.028130890F,.028127109F,.028126013F},
  {.979404753F,.979400707F,.979382903F,.979294365F,.978963015F,.977814467F,.974724321F,.967198482F,
   .949079658F,.900850129F,.763150445F,.465922172F,.201263280F,.087752441F,.045717679F,.028470605F,
   .020527177F,.016530279F,.014513511F,.013600351F,.013360426F,.013548894F,.013959436F,.014443426F,
   .014885444F,.015225430F,.015459285F,.015601803F,.015682487F,.015724876F,.015745811F,.015755612F,
   .015760544F,.015762964F,.015764053F,.015764589F,.015764815F,.015764880F}
}};
constexpr std::array<Spectrum, 3> kCie{{
  {.000064692F,.000219410F,.001120574F,.003766613F,.011880554F,.023286442F,.034559418F,.037223790F,
   .032418376F,.021233206F,.010490991F,.003295838F,.000507035F,.000948674F,.006273718F,.016864624F,
   .028689649F,.042674812F,.056254748F,.069470397F,.083053152F,.086126096F,.090466138F,.085003865F,
   .070906669F,.050628892F,.035473962F,.021468210F,.012516457F,.006804582F,.003464566F,.001497610F,
   .000769700F,.000407368F,.000169010F,.000095225F,.000049031F,.000019996F},
  {.000001844F,.000006205F,.000031010F,.000104748F,.000353641F,.000951471F,.002282263F,.004207329F,
   .006688798F,.009888396F,.015249451F,.021418311F,.033422930F,.051310013F,.070402084F,.087838707F,
   .094249054F,.097956670F,.094152186F,.086781024F,.078856534F,.063526703F,.053741417F,.042646064F,
   .031617349F,.020885206F,.013860110F,.008102640F,.004630102F,.002491380F,.001259303F,.000541647F,
   .000277953F,.000147108F,.000061033F,.000034387F,.000017706F,.000007221F},
  {.000305017F,.001036807F,.005313136F,.017954393F,.057077582F,.113651619F,.173358726F,.196206576F,
   .186082371F,.139950475F,.089174529F,.047896211F,.028145625F,.016137662F,.007759102F,.004296148F,
   .002005509F,.000861471F,.000369039F,.000191429F,.000149556F,.000092311F,.000068135F,.000028826F,
   .000015767F,.000003941F,.000001584F,0,0,0,0,0,0,0,0,0,0,0}
}};
constexpr auto kToRgb = [] {
  std::array<Spectrum, 3> out{};
  for (std::size_t i = 0; i < 38; ++i) {
    out[0][i] = 3.240969942F * kCie[0][i] - 1.537383178F * kCie[1][i] - .498610760F * kCie[2][i];
    out[1][i] = -.969243636F * kCie[0][i] + 1.875967502F * kCie[1][i] + .041555057F * kCie[2][i];
    out[2][i] = .055630080F * kCie[0][i] - .203976959F * kCie[1][i] + 1.056971514F * kCie[2][i];
  }
  return out;
}();
constexpr float kMinimumReflectance = 1e-5F;

PaintPixel pixel(const float* p) noexcept { return {p[0], p[1], p[2], p[3]}; }

std::size_t result_slot(const PaintPixel& a, const PaintPixel& b, float amount) noexcept {
  std::uint32_t hash = std::bit_cast<std::uint32_t>(amount);
  for (std::size_t c = 0; c < 4; ++c) {
    hash = (hash ^ std::bit_cast<std::uint32_t>(a[c])) * 0x9e3779b1U;
    hash = (hash ^ std::bit_cast<std::uint32_t>(b[c])) * 0x85ebca77U;
  }
  return (hash ^ (hash >> 16)) & 511U;
}

// Four independent wavelengths at once. This keeps the exact spectral model
// affordable for wet feedback; the scalar fallback has the same operation order.
struct Four {
#if defined(__SSE2__) || defined(_M_X64)
  __m128 v;
  static Four fill(float f) noexcept { return {_mm_set1_ps(f)}; }
  static Four load(const float* p) noexcept { return {_mm_loadu_ps(p)}; }
  void store(float* p) const noexcept { _mm_storeu_ps(p, v); }
  friend Four operator+(Four a, Four b) noexcept { return {_mm_add_ps(a.v, b.v)}; }
  friend Four operator-(Four a, Four b) noexcept { return {_mm_sub_ps(a.v, b.v)}; }
  friend Four operator*(Four a, Four b) noexcept { return {_mm_mul_ps(a.v, b.v)}; }
  friend Four operator/(Four a, Four b) noexcept { return {_mm_div_ps(a.v, b.v)}; }
  friend Four max(Four a, Four b) noexcept { return {_mm_max_ps(a.v, b.v)}; }
  friend Four min(Four a, Four b) noexcept { return {_mm_min_ps(a.v, b.v)}; }
  friend Four sqrt(Four a) noexcept { return {_mm_sqrt_ps(a.v)}; }
#elif defined(__aarch64__) || defined(_M_ARM64)
  float32x4_t v;
  static Four fill(float f) noexcept { return {vdupq_n_f32(f)}; }
  static Four load(const float* p) noexcept { return {vld1q_f32(p)}; }
  void store(float* p) const noexcept { vst1q_f32(p, v); }
  friend Four operator+(Four a, Four b) noexcept { return {vaddq_f32(a.v, b.v)}; }
  friend Four operator-(Four a, Four b) noexcept { return {vsubq_f32(a.v, b.v)}; }
  friend Four operator*(Four a, Four b) noexcept { return {vmulq_f32(a.v, b.v)}; }
  friend Four operator/(Four a, Four b) noexcept { return {vdivq_f32(a.v, b.v)}; }
  friend Four max(Four a, Four b) noexcept { return {vmaxq_f32(a.v, b.v)}; }
  friend Four min(Four a, Four b) noexcept { return {vminq_f32(a.v, b.v)}; }
  friend Four sqrt(Four a) noexcept { return {vsqrtq_f32(a.v)}; }
#else
  std::array<float, 4> v;
  static Four fill(float f) noexcept { return {{f, f, f, f}}; }
  static Four load(const float* p) noexcept { return {{p[0], p[1], p[2], p[3]}}; }
  void store(float* p) const noexcept { std::copy(v.begin(), v.end(), p); }
  friend Four operator+(Four a, Four b) noexcept { for (int i = 0; i < 4; ++i) a.v[i] += b.v[i]; return a; }
  friend Four operator-(Four a, Four b) noexcept { for (int i = 0; i < 4; ++i) a.v[i] -= b.v[i]; return a; }
  friend Four operator*(Four a, Four b) noexcept { for (int i = 0; i < 4; ++i) a.v[i] *= b.v[i]; return a; }
  friend Four operator/(Four a, Four b) noexcept { for (int i = 0; i < 4; ++i) a.v[i] /= b.v[i]; return a; }
  friend Four max(Four a, Four b) noexcept { for (int i = 0; i < 4; ++i) a.v[i] = std::max(a.v[i], b.v[i]); return a; }
  friend Four min(Four a, Four b) noexcept { for (int i = 0; i < 4; ++i) a.v[i] = std::min(a.v[i], b.v[i]); return a; }
  friend Four sqrt(Four a) noexcept { for (auto& f : a.v) f = std::sqrt(f); return a; }
#endif
};

// The constant tables with every value repeated across the four lanes, so the
// per-pixel loops load them instead of broadcasting each value.
using Lanes = std::array<std::array<float, 4>, 38>;
constexpr Lanes lanes(const Spectrum& values) {
  Lanes out{};
  for (std::size_t i = 0; i < 38; ++i) out[i] = {values[i], values[i], values[i], values[i]};
  return out;
}
alignas(16) constexpr std::array<Lanes, 7> kBaseLanes{lanes(kBases[0]), lanes(kBases[1]), lanes(kBases[2]),
    lanes(kBases[3]), lanes(kBases[4]), lanes(kBases[5]), lanes(kBases[6])};
alignas(16) constexpr std::array<Lanes, 3> kToRgbLanes{lanes(kToRgb[0]), lanes(kToRgb[1]), lanes(kToRgb[2])};
alignas(16) constexpr Lanes kLuminanceLanes = lanes(kCie[1]);

void prepare(Sample& sample, const PaintPixel& p) noexcept {
  if (sample.rgba == p) return;
  sample.rgba = p;
  for (std::size_t c = 0; c < 3; ++c) sample.color[c] = std::clamp(p[c] / p[3], 0.F, 1.F);
  const float w = std::min({sample.color[0], sample.color[1], sample.color[2]});
  const float r = sample.color[0] - w, g = sample.color[1] - w, b = sample.color[2] - w;
  const std::array<float, 7> weights{w, std::min(g, b), std::min(r, b), std::min(r, g),
      std::max(0.F, std::min(r - b, r - g)), std::max(0.F, std::min(g - b, g - r)),
      std::max(0.F, std::min(b - r, b - g))};
  // This decomposition has at most three nonzero bases: white, one secondary,
  // and one primary. Keep their order, but avoid four zero products per band.
  std::array<const Spectrum*, 3> bases{};
  std::array<float, 3> factors{};
  std::size_t count = 0;
  for (std::size_t c = 0; c < weights.size(); ++c) if (weights[c] > 0) {
    bases[count] = &kBases[c];
    factors[count++] = weights[c];
  }
  Spectrum reflected{};
  const auto one = Four::fill(1), two = Four::fill(2), floor = Four::fill(kMinimumReflectance);
  std::size_t i = 0;
  for (; i + 4 <= 38; i += 4) {
    auto r4 = Four::fill(0);
    for (std::size_t c = 0; c < count; ++c) r4 = r4 + Four::fill(factors[c]) * Four::load(bases[c]->data() + i);
    r4 = max(r4, floor);
    r4.store(reflected.data() + i);
    ((one - r4) * (one - r4) / (two * r4)).store(sample.absorption.data() + i);
  }
  for (; i < 38; ++i) {
    float reflectance = 0;
    for (std::size_t c = 0; c < count; ++c) reflectance += factors[c] * (*bases[c])[i];
    reflectance = std::max(kMinimumReflectance, reflectance);
    sample.absorption[i] = (1 - reflectance) * (1 - reflectance) / (2 * reflectance);
    reflected[i] = reflectance;
  }
  sample.luminance = 0;
  for (i = 0; i < 38; ++i) sample.luminance += reflected[i] * kCie[1][i];
}

float reflectance(float absorption) noexcept {
  // Rationalized Kubelka--Munk inverse avoids cancellation in dark pigments.
  return 1 / (1 + absorption + std::sqrt(absorption * (absorption + 2)));
}

PaintPixel integrate(const Spectrum& values, float alpha) noexcept {
  PaintPixel out{0, 0, 0, alpha};
  for (std::size_t c = 0; c < 3; ++c) {
    auto sum = Four::fill(0);
    std::size_t i = 0;
    for (; i + 4 <= 38; i += 4) sum = sum + Four::load(values.data() + i) * Four::load(kToRgb[c].data() + i);
    std::array<float, 4> lanes;
    sum.store(lanes.data());
    for (float lane : lanes) out[c] += lane;
    for (; i < 38; ++i) out[c] += values[i] * kToRgb[c][i];
    out[c] = std::clamp(out[c], 0.F, 1.F) * alpha;
  }
  return out;
}

// Transpose neighboring RGBA pixels so one lane follows each paint pixel.
std::array<Four, 4> load_pixels(const float* p) noexcept {
#if defined(__SSE2__) || defined(_M_X64)
  auto r = _mm_loadu_ps(p), g = _mm_loadu_ps(p + 4), b = _mm_loadu_ps(p + 8), a = _mm_loadu_ps(p + 12);
  _MM_TRANSPOSE4_PS(r, g, b, a);
  return {Four{r}, Four{g}, Four{b}, Four{a}};
#elif defined(__aarch64__) || defined(_M_ARM64)
  const auto values = vld4q_f32(p);
  return {Four{values.val[0]}, Four{values.val[1]}, Four{values.val[2]}, Four{values.val[3]}};
#else
  return {Four{{p[0], p[4], p[8], p[12]}}, Four{{p[1], p[5], p[9], p[13]}},
          Four{{p[2], p[6], p[10], p[14]}}, Four{{p[3], p[7], p[11], p[15]}}};
#endif
}

void store_pixels(std::array<Four, 4> p, float* out) noexcept {
#if defined(__SSE2__) || defined(_M_X64)
  _MM_TRANSPOSE4_PS(p[0].v, p[1].v, p[2].v, p[3].v);
  for (std::size_t i = 0; i < 4; ++i) p[i].store(out + i * 4);
#elif defined(__aarch64__) || defined(_M_ARM64)
  const float32x4x4_t values{{p[0].v, p[1].v, p[2].v, p[3].v}};
  vst4q_f32(out, values);
#else
  for (std::size_t i = 0; i < 4; ++i) for (std::size_t c = 0; c < 4; ++c) out[i * 4 + c] = p[c].v[i];
#endif
}

struct PixelSpectra final {
  std::array<Four, 38> absorption;
  Four luminance;
};

PixelSpectra prepare_pixels(const std::array<Four, 4>& p) noexcept {
  const auto zero = Four::fill(0), one = Four::fill(1), two = Four::fill(2);
  const auto r0 = min(one, max(zero, p[0] / p[3]));
  const auto g0 = min(one, max(zero, p[1] / p[3]));
  const auto b0 = min(one, max(zero, p[2] / p[3]));
  const auto w = min(r0, min(g0, b0));
  const auto r = r0 - w, g = g0 - w, b = b0 - w;
  const std::array<Four, 7> weights{w, min(g, b), min(r, b), min(r, g),
      max(zero, min(r - b, r - g)), max(zero, min(g - b, g - r)), max(zero, min(b - r, b - g))};
  std::array<std::size_t, 7> active{};
  std::size_t count = 0;
  for (std::size_t c = 0; c < weights.size(); ++c) {
    std::array<float, 4> lanes;
    weights[c].store(lanes.data());
    if (std::any_of(lanes.begin(), lanes.end(), [](float value) { return value > 0; })) active[count++] = c;
  }
  // Base by base, in the same order as a per-wavelength sum over them.
  std::array<Four, 38> reflected;
  reflected.fill(zero);
  for (std::size_t j = 0; j < count; ++j) {
    const auto weight = weights[active[j]];
    const auto& base = kBaseLanes[active[j]];
    for (std::size_t i = 0; i < 38; ++i) reflected[i] = reflected[i] + weight * Four::load(base[i].data());
  }
  PixelSpectra result;
  result.luminance = zero;
  const auto floor = Four::fill(kMinimumReflectance);
  for (std::size_t i = 0; i < 38; ++i) {
    const auto value = max(reflected[i], floor);
    result.absorption[i] = (one - value) * (one - value) / (two * value);
    result.luminance = result.luminance + value * Four::load(kLuminanceLanes[i].data());
  }
  return result;
}

double weighted_sum(Four values, const double* weights) noexcept {
#if defined(__SSE2__) || defined(_M_X64)
  const auto low = _mm_mul_pd(_mm_cvtps_pd(values.v), _mm_loadu_pd(weights));
  const auto high = _mm_mul_pd(_mm_cvtps_pd(_mm_movehl_ps(values.v, values.v)), _mm_loadu_pd(weights + 2));
  const auto sum = _mm_add_pd(low, high);
  return _mm_cvtsd_f64(sum) + _mm_cvtsd_f64(_mm_unpackhi_pd(sum, sum));
#elif defined(__aarch64__) || defined(_M_ARM64)
  const auto low = vmulq_f64(vcvt_f64_f32(vget_low_f32(values.v)), vld1q_f64(weights));
  const auto high = vmulq_f64(vcvt_f64_f32(vget_high_f32(values.v)), vld1q_f64(weights + 2));
  return vaddvq_f64(vaddq_f64(low, high));
#else
  return values.v[0] * weights[0] + values.v[1] * weights[1] + values.v[2] * weights[2] + values.v[3] * weights[3];
#endif
}

// Whether mix_four's four-lane spectral path applies: otherwise uniform pixels
// and pixels with nothing to mix take the per-pixel path.
bool four_lanes(const float* a, const float* b, float amount, bool fixed_second) noexcept {
  const auto second_at = [&](std::size_t i) { return b + (fixed_second ? 0 : i * 4); };
  if (pixel(a) == pixel(a + 4) && pixel(a) == pixel(a + 8) && pixel(a) == pixel(a + 12) &&
      (fixed_second || (pixel(b) == pixel(b + 4) && pixel(b) == pixel(b + 8) && pixel(b) == pixel(b + 12))))
    return false;
  for (std::size_t i = 0; i < 4; ++i)
    if (amount <= 0 || amount >= 1 || a[i * 4 + 3] <= 0 || second_at(i)[3] <= 0 || pixel(a + i * 4) == pixel(second_at(i)))
      return false;
  return true;
}

// Whether Average::add_four pools four pixels' spectra at once: uniform or
// partly empty pixels go one by one.
bool pools_four(const float* p) noexcept {
  return !(p[3] <= 0 || p[7] <= 0 || p[11] <= 0 || p[15] <= 0 ||
           (pixel(p) == pixel(p + 4) && pixel(p) == pixel(p + 8) && pixel(p) == pixel(p + 12)));
}

// Identical straight colors retain their exact hue even at different opacity.
void keep_hues(const float* a, const float* b, bool fixed_second, std::size_t count, float* values) noexcept {
  for (std::size_t i = 0; i < count; ++i) {
    const float* second = b + (fixed_second ? 0 : i * 4);
    if (a[i * 4 + 3] == second[3]) continue;
    std::array<float, 3> ca, cb;
    for (std::size_t c = 0; c < 3; ++c) {
      ca[c] = std::clamp(a[i * 4 + c] / a[i * 4 + 3], 0.F, 1.F);
      cb[c] = std::clamp(second[c] / second[3], 0.F, 1.F);
    }
    if (ca == cb) for (std::size_t c = 0; c < 3; ++c) values[i * 4 + c] = ca[c] * values[i * 4 + 3];
  }
}

#ifdef VECTO_PIGMENT_AVX2
#if defined(_MSC_VER)
#if defined(__clang__)
__attribute__((target("xsave")))
#endif
bool detect_avx2() noexcept {
  int info[4];
  __cpuid(info, 0);
  if (info[0] < 7) return false;
  __cpuid(info, 1);
  // The OS must also save the YMM registers (OSXSAVE, then XCR0).
  if ((info[2] & (1 << 27)) == 0 || (info[2] & (1 << 28)) == 0 || (_xgetbv(0) & 6) != 6) return false;
  __cpuidex(info, 7, 0);
  return (info[1] & (1 << 5)) != 0;
}
#else
bool detect_avx2() noexcept { return __builtin_cpu_supports("avx2"); }
#endif
bool avx2() noexcept {
  static const bool supported = detect_avx2();
  return supported;
}

// The four-lane kernels eight lanes wide: the same operations in the same order
// per lane, so results are identical. Lanes that need no base only add zeros.
struct Eight final {
  __m256 v;
};
// Wavelength i's seven base values, then a zero.
alignas(32) constexpr auto kBaseRows = [] {
  std::array<std::array<float, 8>, 38> rows{};
  for (std::size_t i = 0; i < 38; ++i)
    for (std::size_t c = 0; c < 7; ++c) rows[i][c] = kBases[c][i];
  return rows;
}();
struct EightSpectra final {
  std::array<Eight, 38> absorption;
  Eight luminance;
};

VECTO_AVX2 void load_eight(const float* p, std::array<Eight, 4>& out) noexcept {
  const auto low = load_pixels(p), high = load_pixels(p + 16);
  for (std::size_t c = 0; c < 4; ++c) out[c].v = _mm256_insertf128_ps(_mm256_castps128_ps256(low[c].v), high[c].v, 1);
}

VECTO_AVX2 void store_eight(const std::array<Eight, 4>& p, float* out) noexcept {
  std::array<Four, 4> low, high;
  for (std::size_t c = 0; c < 4; ++c) {
    low[c].v = _mm256_castps256_ps128(p[c].v);
    high[c].v = _mm256_extractf128_ps(p[c].v, 1);
  }
  store_pixels(low, out);
  store_pixels(high, out + 16);
}

VECTO_AVX2 void prepare_eight(const std::array<Eight, 4>& p, EightSpectra& out) noexcept {
  const auto zero = _mm256_setzero_ps(), one = _mm256_set1_ps(1), two = _mm256_set1_ps(2);
  const auto r0 = _mm256_min_ps(one, _mm256_max_ps(zero, _mm256_div_ps(p[0].v, p[3].v)));
  const auto g0 = _mm256_min_ps(one, _mm256_max_ps(zero, _mm256_div_ps(p[1].v, p[3].v)));
  const auto b0 = _mm256_min_ps(one, _mm256_max_ps(zero, _mm256_div_ps(p[2].v, p[3].v)));
  const auto w = _mm256_min_ps(r0, _mm256_min_ps(g0, b0));
  const auto r = _mm256_sub_ps(r0, w), g = _mm256_sub_ps(g0, w), b = _mm256_sub_ps(b0, w);
  const std::array<Eight, 6> weights{{{_mm256_min_ps(g, b)}, {_mm256_min_ps(r, b)}, {_mm256_min_ps(r, g)},
      {_mm256_max_ps(zero, _mm256_min_ps(_mm256_sub_ps(r, b), _mm256_sub_ps(r, g)))},
      {_mm256_max_ps(zero, _mm256_min_ps(_mm256_sub_ps(g, b), _mm256_sub_ps(g, r)))},
      {_mm256_max_ps(zero, _mm256_min_ps(_mm256_sub_ps(b, r), _mm256_sub_ps(b, g)))}}};
  // Each pixel has at most one secondary and one primary base: pick them per
  // lane (index 7 is a zero base) instead of summing all seven. The sum then
  // skips only exact zeros, so it rounds as the four-lane kernel's does.
  __m256 secondary = zero, primary = zero;
  __m256i secondary_base = _mm256_set1_epi32(7), primary_base = _mm256_set1_epi32(7);
  for (int c = 0; c < 6; ++c) {
    const auto value = weights[std::size_t(c)].v;
    const auto chosen = _mm256_cmp_ps(value, zero, _CMP_GT_OQ);
    auto& weight = c < 3 ? secondary : primary;
    auto& base = c < 3 ? secondary_base : primary_base;
    weight = _mm256_blendv_ps(weight, value, chosen);
    base = _mm256_castps_si256(_mm256_blendv_ps(_mm256_castsi256_ps(base),
                                                 _mm256_castsi256_ps(_mm256_set1_epi32(c + 1)), chosen));
  }
  const auto floor = _mm256_set1_ps(kMinimumReflectance);
  out.luminance.v = zero;
  for (std::size_t i = 0; i < 38; ++i) {
    const auto bases = _mm256_load_ps(kBaseRows[i].data());
    const auto white = _mm256_mul_ps(w, _mm256_broadcast_ss(&kBases[0][i]));
    const auto tinted = _mm256_add_ps(white, _mm256_mul_ps(secondary, _mm256_permutevar8x32_ps(bases, secondary_base)));
    const auto value = _mm256_max_ps(_mm256_add_ps(tinted, _mm256_mul_ps(primary, _mm256_permutevar8x32_ps(bases, primary_base))), floor);
    const auto clear = _mm256_sub_ps(one, value);
    out.absorption[i].v = _mm256_div_ps(_mm256_mul_ps(clear, clear), _mm256_mul_ps(two, value));
    out.luminance.v = _mm256_add_ps(out.luminance.v, _mm256_mul_ps(value, _mm256_broadcast_ss(&kCie[1][i])));
  }
}

// mix_four's spectral path for eight pixels; `fixed` is the one second pixel's
// spectrum, or null when b holds eight pixels.
VECTO_AVX2 void mix_eight_lanes(const float* a, const float* b, const Sample* fixed, float amount, float* values) noexcept {
  std::array<Eight, 4> pixels_a, pixels_b;
  load_eight(a, pixels_a);
  EightSpectra first, second;
  prepare_eight(pixels_a, first);
  if (fixed) {
    for (std::size_t c = 0; c < 4; ++c) pixels_b[c].v = _mm256_set1_ps(b[c]);
    for (std::size_t i = 0; i < 38; ++i) second.absorption[i].v = _mm256_set1_ps(fixed->absorption[i]);
    second.luminance.v = _mm256_set1_ps(fixed->luminance);
  } else {
    load_eight(b, pixels_b);
    prepare_eight(pixels_b, second);
  }
  const auto zero = _mm256_setzero_ps(), one = _mm256_set1_ps(1), two = _mm256_set1_ps(2);
  const auto ma = _mm256_mul_ps(_mm256_set1_ps(1 - amount), pixels_a[3].v);
  const auto mb = _mm256_mul_ps(_mm256_set1_ps(amount), pixels_b[3].v);
  const auto alpha = _mm256_add_ps(ma, mb);
  const auto tinted = _mm256_mul_ps(mb, second.luminance.v);
  const auto t = _mm256_div_ps(tinted, _mm256_add_ps(_mm256_mul_ps(ma, first.luminance.v), tinted));
  const auto rest = _mm256_sub_ps(one, t);
  std::array<Eight, 4> result{{{zero}, {zero}, {zero}, {alpha}}};
  for (std::size_t i = 0; i < 38; ++i) {
    const auto k = _mm256_add_ps(_mm256_mul_ps(first.absorption[i].v, rest), _mm256_mul_ps(second.absorption[i].v, t));
    const auto root = _mm256_sqrt_ps(_mm256_mul_ps(k, _mm256_add_ps(k, two)));
    const auto reflected = _mm256_div_ps(one, _mm256_add_ps(_mm256_add_ps(one, k), root));
    for (std::size_t c = 0; c < 3; ++c)
      result[c].v = _mm256_add_ps(result[c].v, _mm256_mul_ps(reflected, _mm256_broadcast_ss(&kToRgb[c][i])));
  }
  for (std::size_t c = 0; c < 3; ++c) result[c].v = _mm256_mul_ps(_mm256_min_ps(one, _mm256_max_ps(zero, result[c].v)), alpha);
  store_eight(result, values);
}

// Eight pixels' absorption (38 rows of eight lanes) and luminance.
VECTO_AVX2 void spectra_eight(const float* p, float* absorption, float* luminance) noexcept {
  std::array<Eight, 4> pixels;
  load_eight(p, pixels);
  EightSpectra spectra;
  prepare_eight(pixels, spectra);
  for (std::size_t i = 0; i < 38; ++i) _mm256_storeu_ps(absorption + i * 8, spectra.absorption[i].v);
  _mm256_storeu_ps(luminance, spectra.luminance.v);
}
#endif

}  // namespace

Sample& Mixer::prepare_second(const PaintPixel& p) noexcept {
  for (auto& sample : b_) if (sample.rgba == p) return sample;
  auto& sample = b_[next_b_];
  next_b_ ^= 1;
  prepare(sample, p);
  return sample;
}

const SpectralTables& spectral_tables() noexcept {
  static const SpectralTables tables = [] {
    SpectralTables out;
    for (std::size_t i = 0; i < 38; ++i) {
      for (std::size_t b = 0; b < kBases.size(); ++b) out.bases[i][b] = kBases[b][i];
      out.rgb_luminance[i] = {kToRgb[0][i], kToRgb[1][i], kToRgb[2][i], kCie[1][i]};
    }
    out.minimum_reflectance = kMinimumReflectance;
    return out;
  }();
  return tables;
}

PaintPixel Mixer::mix(const float* a, const float* b, float amount) noexcept {
  const auto pa = pixel(a), pb = pixel(b);
  if (amount <= 0 || pa == pb) return pa;
  if (amount >= 1) return pb;
  if (last_.amount == amount && last_.a == pa && last_.b == pb) return last_.value;
  const float ma = (1 - amount) * pa[3], mb = amount * pb[3], alpha = ma + mb;
  if (pa[3] <= 0 || pb[3] <= 0) {
    // Empty pixels contain no black (or white) pigment.
    PaintPixel out{};
    for (std::size_t c = 0; c < 4; ++c) out[c] = pa[c] * (1 - amount) + pb[c] * amount;
    return out;
  }
  auto& cached = results_[result_slot(pa, pb, amount)];
  if (cached.amount == amount && cached.a == pa && cached.b == pb) return cached.value;
  prepare(a_, pa);
  // Wet softening alternates its fixed mean with the fixed fresh ink. Retain
  // both spectra instead of rebuilding one of them for every mixed pixel.
  const auto* second = &prepare_second(pb);
  PaintPixel result;
  if (a_.color == second->color) {
    result = {a_.color[0] * alpha, a_.color[1] * alpha, a_.color[2] * alpha, alpha};
  } else {
    // Alpha weights actual paint, not its RGB values. Luminance compensates for
    // tint strength of reconstructed RGB pigments. Amount remains linear so Wet
    // and Load retain their existing per-distance meaning.
    const float t = mb * second->luminance / (ma * a_.luminance + mb * second->luminance);
    Spectrum values{};
    const auto ta = Four::fill(1 - t), tb = Four::fill(t), one = Four::fill(1), two = Four::fill(2);
    std::size_t i = 0;
    for (; i + 4 <= 38; i += 4) {
      const auto k = Four::load(a_.absorption.data() + i) * ta + Four::load(second->absorption.data() + i) * tb;
      (one / (one + k + sqrt(k * (k + two)))).store(values.data() + i);
    }
    for (; i < 38; ++i)
      values[i] = reflectance(a_.absorption[i] * (1 - t) + second->absorption[i] * t);
    result = integrate(values, alpha);
  }
  last_ = cached = {pa, pb, result, amount};
  return result;
}

void Mixer::mix_four(const float* a, const float* b, float amount, float* out, bool fixed_second) noexcept {
  const auto second_at = [&](std::size_t i) { return b + (fixed_second ? 0 : i * 4); };
  if (!four_lanes(a, b, amount, fixed_second)) {
    // Uniform pixels compute once: the rest repeat the last result.
    std::array<PaintPixel, 4> result;
    for (std::size_t j = 0; j < 4; ++j) result[j] = mix(a + j * 4, second_at(j), amount);
    for (std::size_t j = 0; j < 4; ++j) std::copy(result[j].begin(), result[j].end(), out + j * 4);
    return;
  }
  const auto pixels_a = load_pixels(a);
  const auto first = prepare_pixels(pixels_a);
  const auto pixels_b = fixed_second ? std::array<Four, 4>{Four::fill(b[0]), Four::fill(b[1]), Four::fill(b[2]), Four::fill(b[3])}
                                    : load_pixels(b);
  PixelSpectra second;
  if (fixed_second) {
    const auto& sample = prepare_second(pixel(b));
    for (std::size_t i = 0; i < 38; ++i) second.absorption[i] = Four::fill(sample.absorption[i]);
    second.luminance = Four::fill(sample.luminance);
  } else second = prepare_pixels(pixels_b);
  const auto one = Four::fill(1), two = Four::fill(2);
  const auto ma = Four::fill(1 - amount) * pixels_a[3], mb = Four::fill(amount) * pixels_b[3];
  const auto alpha = ma + mb;
  const auto t = mb * second.luminance / (ma * first.luminance + mb * second.luminance);
  std::array<Four, 4> result{Four::fill(0), Four::fill(0), Four::fill(0), alpha};
  for (std::size_t i = 0; i < 38; ++i) {
    const auto k = first.absorption[i] * (one - t) + second.absorption[i] * t;
    const auto reflected = one / (one + k + sqrt(k * (k + two)));
    for (std::size_t c = 0; c < 3; ++c) result[c] = result[c] + reflected * Four::load(kToRgbLanes[c][i].data());
  }
  for (std::size_t c = 0; c < 3; ++c) result[c] = min(one, max(Four::fill(0), result[c])) * alpha;
  std::array<float, 16> values;
  store_pixels(result, values.data());
  keep_hues(a, b, fixed_second, 4, values.data());
  std::copy(values.begin(), values.end(), out);
}

void Mixer::mix_eight(const float* a, const float* b, float amount, float* out, bool fixed_second) noexcept {
  const float* b_high = fixed_second ? b : b + 16;
#ifdef VECTO_PIGMENT_AVX2
  if (avx2() && four_lanes(a, b, amount, fixed_second) && four_lanes(a + 16, b_high, amount, fixed_second)) {
    std::array<float, 32> values;
    mix_eight_lanes(a, b, fixed_second ? &prepare_second(pixel(b)) : nullptr, amount, values.data());
    keep_hues(a, b, fixed_second, 8, values.data());
    std::copy(values.begin(), values.end(), out);
    return;
  }
#endif
  mix_four(a, b, amount, out, fixed_second);
  mix_four(a + 16, b_high, amount, out + 16, fixed_second);
}

void Average::add(const float* p, double weight) noexcept {
  if (weight <= 0) return;
  weight_ += weight;
  if (p[3] <= 0) return;
  prepare(sample_, pixel(p));
  if (alpha_ == 0) first_ = sample_.color;
  else uniform_ = uniform_ && first_ == sample_.color;
  const double amount = weight * p[3];
  alpha_ += amount;
  const double concentration = amount * sample_.luminance;
  concentration_ += concentration;
  for (std::size_t i = 0; i < 38; ++i) absorption_[i] += concentration * sample_.absorption[i];
}

void Average::add_four(const float* p, const double* weights) noexcept {
  if (!pools_four(p)) {
    for (std::size_t i = 0; i < 4; ++i) add(p + i * 4, weights[i]);
    return;
  }
  const auto spectra = prepare_pixels(load_pixels(p));
  std::array<float, 38 * 4> absorption;
  std::array<float, 4> luminance;
  for (std::size_t i = 0; i < 38; ++i) spectra.absorption[i].store(absorption.data() + i * 4);
  spectra.luminance.store(luminance.data());
  add_spectra(p, weights, absorption.data(), 4, luminance.data());
}

void Average::add_eight(const float* p, const double* weights) noexcept {
#ifdef VECTO_PIGMENT_AVX2
  if (avx2() && pools_four(p) && pools_four(p + 16)) {
    std::array<float, 38 * 8> absorption;
    std::array<float, 8> luminance;
    spectra_eight(p, absorption.data(), luminance.data());
    add_spectra(p, weights, absorption.data(), 8, luminance.data());
    add_spectra(p + 16, weights + 4, absorption.data() + 4, 8, luminance.data() + 4);
    return;
  }
#endif
  add_four(p, weights);
  add_four(p + 16, weights + 4);
}

// Four pixels' spectra: wavelength i's four lanes start at absorption[i * stride].
void Average::add_spectra(const float* p, const double* weights, const float* absorption, std::size_t stride,
                          const float* luminance) noexcept {
  std::array<double, 4> concentration{};
  for (std::size_t i = 0; i < 4; ++i) {
    if (weights[i] <= 0) continue;
    std::array<float, 3> color;
    for (std::size_t c = 0; c < 3; ++c) color[c] = std::clamp(p[i * 4 + c] / p[i * 4 + 3], 0.F, 1.F);
    if (alpha_ == 0) first_ = color;
    else uniform_ = uniform_ && first_ == color;
    weight_ += weights[i];
    const double amount = weights[i] * p[i * 4 + 3];
    alpha_ += amount;
    concentration[i] = amount * luminance[i];
    concentration_ += concentration[i];
  }
  for (std::size_t i = 0; i < 38; ++i)
    absorption_[i] += weighted_sum(Four::load(absorption + i * stride), concentration.data());
}

void Average::add(const Average& other) noexcept {
  weight_ += other.weight_;
  if (other.alpha_ == 0) return;
  if (alpha_ == 0) first_ = other.first_;
  else uniform_ = uniform_ && first_ == other.first_;
  uniform_ = uniform_ && other.uniform_;
  alpha_ += other.alpha_;
  concentration_ += other.concentration_;
  for (std::size_t i = 0; i < 38; ++i) absorption_[i] += other.absorption_[i];
}

PaintPixel Average::color() const noexcept {
  if (alpha_ == 0) return {};
  const float alpha = static_cast<float>(alpha_ / weight_);
  if (uniform_) return {first_[0] * alpha, first_[1] * alpha, first_[2] * alpha, alpha};
  Spectrum values{};
  for (std::size_t i = 0; i < 38; ++i) values[i] = reflectance(static_cast<float>(absorption_[i] / concentration_));
  return integrate(values, alpha);
}

}  // namespace vecto::core::paint_pigment
