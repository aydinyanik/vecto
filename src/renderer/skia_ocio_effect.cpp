#include "skia_ocio_effect.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_working_color.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "skia_render_caches.hpp"
#include "vecto/core/half_float.hpp"
#include <algorithm>
#include <cmath>
#include <locale>
#include <regex>
#include <sstream>
#include <stdexcept>

namespace vecto::renderer {
namespace {
// F16 table remainders are at most half an F16 step: scaling by 2^11 keeps them out of
// the subnormal range (flushed on upload) without overflowing for finite F16 values.
constexpr float kRemainderScale = 2048.F, kHalfNormalMin = 6.103515625e-05F;
void replace(std::string& source, const std::string& pattern, const std::string& value) {
  source = std::regex_replace(source, std::regex(pattern), value);
}
// SkSL (ES2) has no array initializers. Move OCIO's constant arrays (the ACES 2 hue
// table, ACES 1 spline knots and coefficients) into nearest-sampled tables. Returns
// the longest array: no OCIO loop runs further than one pass over a table.
std::size_t extract_constant_arrays(std::string& source, color::OcioShader& shader) {
  const std::regex declaration(R"(const\s+(float|int)\s+(\w+)\s*\[\s*(\d+)\s*\]\s*=\s*(?:float|int)\s*\[\s*\d+\s*\]\s*\()");
  std::size_t longest = 0;
  for (std::smatch match; std::regex_search(source, match, declaration);) {
    const auto type = match[1].str(), name = match[2].str();
    const auto begin = std::size_t(match.position(0)), values = begin + std::size_t(match.length(0));
    const auto close = source.find(')', values), end = source.find(';', close);
    if (close == std::string::npos || end == std::string::npos) throw std::runtime_error("Malformed OCIO constant array");
    color::OcioTexture table{name+"_table", 0, 1, 0, false, {}};
    std::istringstream stream(std::regex_replace(source.substr(values, close-values), std::regex(","), " "));
    stream.imbue(std::locale::classic());
    for (float value; stream >> value;) table.pixels.push_back({value, 0, 0, 1});
    table.width = unsigned(table.pixels.size());
    if (!stream.eof() || std::to_string(table.width) != match[3].str())
      throw std::runtime_error("Malformed OCIO constant array");
    longest = std::max(longest, table.pixels.size());
    const auto node = "node_"+table.sampler+"(float2(float(k),0)).r";
    source.replace(begin, end+1-begin, type == "int" ? "int "+name+"_at(int k) { return int(floor("+node+"+.5)); }"
                                                     : "float "+name+"_at(int k) { return "+node+"; }");
    replace(source, "\\b"+name+"\\s*\\[([^\\[\\]]*)\\]", name+"_at($1)");
    shader.textures.push_back(std::move(table));
  }
  return longest;
}
// SkSL (ES2) only has for loops with a constant bound and their own index. Bound
// OCIO's while loops (the ACES 2 hue binary search) and for loops over an outer index
// (the ACES 1 spline knot search), breaking where the original condition fails.
void bound_loops(std::string& source, std::size_t limit) {
  const std::regex loop(R"(\bwhile\s*\(([^\n]*)\)\s*\{|\bfor\s*\(\s*(\w+)\s*=\s*([^;]+);\s*([^;]+);\s*\+\+\s*(\w+)\s*\)\s*\{)");
  std::string result;
  int index = 0;
  auto from = source.cbegin();
  for (std::smatch m; std::regex_search(from, source.cend(), m, loop); from = m.suffix().first) {
    const auto counter = "vecto_loop"+std::to_string(index++);
    result.append(from, m[0].first);
    result += "for (int "+counter+"=0; "+counter+"<"+std::to_string(limit)+"; ++"+counter+") { ";
    if (m[1].matched) {
      result += "if (!("+m[1].str()+")) break;";
    } else {
      if (m[2].str() != m[5].str()) throw std::runtime_error("Unsupported OCIO shader loop");
      // The outer index keeps its exit value, as the code after the loop expects.
      result += "if ("+counter+"==0) "+m[2].str()+"="+m[3].str()+"; else ++"+m[2].str()+
          "; if (!("+m[4].str()+")) break;";
    }
  }
  result.append(from, source.cend());
  source = std::move(result);
}
std::string adapt(color::OcioShader& shader) {
  auto source = shader.source;
  replace(source, "\\bvec([234])\\b", "float$1");
  replace(source, "\\bbvec([234])\\b", "bool$1");
  replace(source, "\\bivec([234])\\b", "int$1");
  replace(source, "\\bmat([234])\\b", "float$1x$1");
  // OCIO's ACES 2 GLSL emits C-style literals (1.0f, 4.f); SkSL rejects the suffix.
  replace(source, "\\b(\\d+\\.\\d*|\\.\\d+)([eE][+-]?\\d+)?[fF]\\b", "$1$2");
  // 32 covers any binary search; linear scans need at most the longest table.
  bound_loops(source, std::max<std::size_t>(32, extract_constant_arrays(source, shader)));
  std::string helpers;
  for (const auto& texture : shader.textures) {
    const auto& n = texture.sampler;
    replace(source,"uniform\\s+sampler[123]D\\s+"+n+"\\s*;", "uniform shader "+n+";");
    replace(source,"\\btexture(?:1D|2D|3D)?\\s*\\(\\s*"+n+"\\s*,", "sample_"+n+"(");
    if (!texture.edge) {
      const auto size = "float2("+std::to_string(texture.width)+","+std::to_string(texture.height)+")";
      helpers += "float4 node_"+n+"(float2 p) { float4 v=float4("+n+".eval(p+.5)); return float4(v.rgb+float3("+n+
          "_low.eval(p+.5).rgb)/"+std::to_string(int(kRemainderScale))+".,v.a); }\n";
      helpers += "float4 sample_"+n+"(float2 p) { float2 u=clamp(p*"+size+"-.5,float2(0),"+size+"-1);";
      if (!texture.linear) helpers += "return node_"+n+"(floor(u+.5)); }\n";
      else {
        // Compute weights in float rather than the device's quantized texture
        // filtering. OCIO also uses 2D tables (e.g. ACES), not only 1D LUTs.
        helpers += "float2 i=floor(u),j=min(i+1,"+size+"-1),t=u-i;";
        if (texture.height == 1)
          helpers += "return mix(node_"+n+"(i),node_"+n+"(j),t.x); }\n";
        else
          helpers += "return mix(mix(node_"+n+"(i),node_"+n+"(float2(j.x,i.y)),t.x),"
              "mix(node_"+n+"(float2(i.x,j.y)),node_"+n+"(j),t.x),t.y); }\n";
      }
    } else {
      const auto size = std::to_string(texture.edge);
      helpers += "float4 node_"+n+"(float3 p) { return float4("+n+
          ".eval(float2(p.x+p.z*"+size+"+.5,p.y+.5))); }\n";
      helpers += "float4 sample_"+n+"(float3 p) { float3 u=clamp(p*"+size+"-.5,0,"+
          std::to_string(texture.edge-1)+");";
      if (!texture.linear) helpers += "return node_"+n+"(floor(u+.5)); }\n";
      else helpers += "float3 i=floor(u),j=min(i+1,"+std::to_string(texture.edge-1)+"),t=u-i; return mix("
          "mix(mix(node_"+n+"(i),node_"+n+"(float3(j.x,i.y,i.z)),t.x),"
          "mix(node_"+n+"(float3(i.x,j.y,i.z)),node_"+n+"(float3(j.x,j.y,i.z)),t.x),t.y),"
          "mix(mix(node_"+n+"(float3(i.x,i.y,j.z)),node_"+n+"(float3(j.x,i.y,j.z)),t.x),"
          "mix(node_"+n+"(float3(i.x,j.y,j.z)),node_"+n+"(j),t.x),t.y),t.z); }\n";
    }
  }
  // Resource declarations must precede sampling helpers; processor functions follow.
  std::string declarations;
  for (const auto& texture : shader.textures) {
    const auto declaration = "uniform shader "+texture.sampler+";";
    replace(source,declaration,""); declarations += declaration+"\n";
    if (!texture.edge) declarations += "uniform shader "+texture.sampler+"_low;\n";
  }
  return declarations+kLightAlphaSksl+helpers+source+R"(
    uniform shader inputImage;
    half4 main(float2 p) {
      float4 pixel=float4(inputImage.eval(p));
      float w=lightWeight(pixel);
      if (w<=0) return half4(pixel);
      float3 result=vecto_transform(float4(pixel.rgb/w,1)).rgb;
      return half4(clamp(result*w,-65504,65504),pixel.a);
    }
  )";
}
} // namespace
SkiaOcioEffect::SkiaOcioEffect(color::OcioShader source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(adapt(source)));
  if (!result.effect) throw std::runtime_error(std::string("OCIO GPU shader: ")+result.errorText.c_str());
  effect_ = std::move(result.effect);
  const auto upload = [this](const std::string& name, const color::OcioTexture& texture) {
    const auto info = SkImageInfo::Make(int(texture.width),int(texture.height),kRGBA_F32_SkColorType,kOpaque_SkAlphaType);
    const SkPixmap pixmap(info,texture.pixels.data(),std::size_t(texture.width)*sizeof(texture.pixels[0]));
    // Ganesh may silently upload an F32 raster as RGBA8. Convert the actual
    // pixels to its supported F16 format, retaining negative/HDR LUT entries.
    auto image = working_raster_image(pixmap);
    if (!image) throw std::runtime_error("Cannot allocate OCIO LUT texture");
    auto shader = image->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,
        SkSamplingOptions(SkFilterMode::kNearest));
    if (!shader) throw std::runtime_error("Cannot create OCIO LUT shader");
    textures_.emplace_back(name,std::move(shader));
  };
  for (const auto& texture : source.textures) {
    if (texture.edge) { upload(texture.sampler,texture); continue; }  // 3D LUT nodes stay F16
    // F16 alone is too coarse for 1D/2D tables such as ACES 2's reach and gamut cusp
    // values; a second table carries each value's scaled F16 remainder. Upload flushes
    // F16 subnormals, so values below the normal range live in the remainder only.
    auto high = texture, low = texture;
    for (std::size_t i = 0; i < texture.pixels.size(); ++i) for (int c = 0; c < 3; ++c) {
      const float value = texture.pixels[i][c];
      high.pixels[i][c] = std::abs(value) < kHalfNormalMin ? 0.F : core::half_to_float(core::float_to_half(value));
      low.pixels[i][c] = (value-high.pixels[i][c])*kRemainderScale;
    }
    upload(texture.sampler,high); upload(texture.sampler+"_low",low);
  }
}
sk_sp<SkShader> SkiaOcioEffect::shader(const sk_sp<SkImage>& input) const {
  SkRuntimeEffectBuilder builder(effect_);
  builder.child("inputImage")=input->makeRawShader(SkTileMode::kClamp,SkTileMode::kClamp,SkSamplingOptions(SkFilterMode::kNearest));
  for (const auto& [name,texture] : textures_) builder.child(name.c_str())=texture;
  return builder.makeShader();
}
namespace detail {
sk_sp<SkShader> ocio_effect_shader(core::EffectType type, const core::OcioEffectSettings& settings,
    const sk_sp<SkImage>& image) {
  // Bounded immutable entries owned by the current renderer context.
  struct Entry { core::EffectType type; core::OcioEffectSettings settings; std::shared_ptr<SkiaOcioEffect> shader; std::size_t bytes; };
  struct Cache { std::vector<Entry> entries; std::size_t bytes{}; };
  auto& state=render_caches().get<Cache>();
  auto& cache=state.entries;
  for (const auto& entry : cache)
    if (entry.type==type && entry.settings==settings) return entry.shader->shader(image);
  color::OcioTransform transform(type,settings);
  auto shader=std::make_shared<SkiaOcioEffect>(transform.shader());
  std::size_t bytes=transform.shader().source.size();
  for (const auto& texture:transform.shader().textures) bytes+=texture.pixels.size()*sizeof(texture.pixels[0]);
  while (!cache.empty() && (cache.size()>=16 || state.bytes+bytes>(128U<<20))) {
    state.bytes-=cache.front().bytes;cache.erase(cache.begin());
  }
  state.bytes+=bytes;cache.push_back({type,settings,shader,bytes});
  return shader->shader(image);
}
} // namespace detail
} // namespace vecto::renderer
