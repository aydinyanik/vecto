#include "skia_field_pass_shader.hpp"
#include "skia_path_field_parameter.hpp"

#include "skia_render_caches.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace vecto::renderer::detail {
namespace {
using Program = core::EvaluatedFieldPassProgram;

std::string number(std::size_t value) { return std::to_string(value); }

// The CPU blend (FieldLayerProgram::operation) of `c` with `o`, keeping `c` when the
// result is not finite.
std::string operation(core::FieldBlendMode mode) {
  using core::FieldBlendMode;
  switch (mode) {
    case FieldBlendMode::add: return "keep(c + o, c)";
    case FieldBlendMode::subtract: return "keep(c - o, c)";
    case FieldBlendMode::multiply: return "keep(c * o, c)";
    case FieldBlendMode::divide: return "(abs(o) > 1e-12 ? keep(c / o, c) : c)";
    case FieldBlendMode::minimum: return "min(c, o)";
    case FieldBlendMode::maximum: return "max(c, o)";
    case FieldBlendMode::difference: return "keep(abs(c - o), c)";
    case FieldBlendMode::exclude: return "keep(c + o - 2.0 * c * o, c)";
    case FieldBlendMode::replace: return "keep(o, c)";
    case FieldBlendMode::average: return "keep((c + o) * 0.5, c)";
    case FieldBlendMode::power: return "keep(field_pow(c, o), c)";
  }
  return "c";
}

// One scope of FieldLayerProgram::scope/apply, unrolled for this stack shape.
void emit_scope(std::string& s, const Program& program, std::int32_t parent, const std::string& id, const std::string& start) {
  s += "float v" + id + " = " + start + "; float m" + id + " = 1.0; bool hv" + id + " = false; bool hm" + id +
      " = false; bool ub" + id + " = false;\n";
  for (std::size_t i = 0; i < program.layers.size(); ++i) {
    const auto& layer = program.layers[i];
    if (layer.parent != parent) continue;
    const bool values = layer.mode == core::FieldLayerMode::value;
    const auto current = (values ? "v" : "m") + id, has = (values ? "hv" : "hm") + id;
    const auto p = [&](int k) { return "P[" + number(i * 5 + std::size_t(k)) + "]"; };
    const auto finish = [&](const std::string& weight) {
      s += current + " = blend_mix(c, n, " + p(0) + weight + "); " + has + " = true;";
    };
    using core::FieldLayerKind;
    switch (layer.kind) {
      case FieldLayerKind::group: {
        const auto child = number(i);
        emit_scope(s, program, std::int32_t(i), child, values ? current : std::string("0.0"));
        s += "{ float mw = ub" + child + " ? m" + child + " : clamp(m" + child + ", 0.0, 1.0); float c = " + current + ";\n";
        if (values) {
          s += "if (hv" + child + ") { float n = c + mw * (v" + child + " - c); "; finish(""); s += " } }\n";
        } else {
          s += "if (hm" + child + " || hv" + child + ") { float o = hv" + child + " ? v" + child + " * mw : m" + child +
              "; float n = " + operation(layer.blend) + "; "; finish("");
          s += " ub" + id + " = ub" + id + " || (ub" + child + " && " + p(0) + " != 0.0); } }\n";
        }
        break;
      }
      case FieldLayerKind::source: {
        // A Path source carries its own contribution: past Radius a Value is absent and a Mask reads zero.
        const bool path = layer.procedural >= 0 && program.procedurals[std::size_t(layer.procedural)].kind == core::FieldKind::path;
        const auto sample = path ? (values ? "path_value" : "path_mask") + number(std::size_t(layer.procedural)) + "(t)"
            : layer.procedural >= 0 ? "float2(procedural" + number(std::size_t(layer.procedural)) + "(t), 1.0)"
            : layer.operand >= 0 ? std::string(program.procedurals.empty() ? "operand" : "operand_at") + "(t, " +
                number(std::size_t(layer.operand)) + ".0, R[" + number(std::size_t(layer.operand)) + "])"
            : "I[" + number(std::size_t(layer.iteration)) + "]";
        s += "{ float2 x = " + sample + "; if (x.y >= 0.0) { float c = " + current + "; float o = " +
            (values ? p(1) + " + (" + p(2) + " - " + p(1) + ") * x.x" : std::string("x.x")) + "; float n = " +
            operation(layer.blend) + "; ";
        finish(values ? " * x.y" : "");
        s += " } }\n";
        break;
      }
      case FieldLayerKind::math:
        s += "{ float c = " + current + "; float o = " + p(2) + "; float n = " + operation(layer.blend) + "; "; finish(""); s += " }\n";
        break;
      case FieldLayerKind::remap:
        s += "{ float c = " + current + "; float n = " + (layer.lut >= 0 ? "lut_at(" + number(std::size_t(layer.lut)) +
            ".0, c, Q[" + number(std::size_t(layer.lut)) + "])" : std::string("c")) + "; "; finish(""); s += " }\n";
        break;
      case FieldLayerKind::rescale:
        s += "{ float c = " + current + "; float e = " + p(4) + " - " + p(3) + "; float n = abs(e) > 1e-12 ? " + p(1) +
            " + (c - " + p(3) + ") / e * (" + p(2) + " - " + p(1) + ") : c; "; finish(""); s += " }\n";
        break;
      case FieldLayerKind::clamp:
        s += "{ float c = " + current + "; float n = clamp(c, min(" + p(1) + ", " + p(2) + "), max(" + p(1) + ", " + p(2) +
            ")); "; finish(""); s += " }\n";
        break;
      case FieldLayerKind::invert:
        s += "{ float c = " + current + "; float n = 1.0 - c; "; finish(""); s += " }\n";
        break;
      case FieldLayerKind::echo: break;  // never compiled (fx_pass_fields.cpp)
    }
  }
}

std::string parameter_child(std::size_t j, core::FieldParameterSlot slot) {
  return "C" + number(j) + "_" + number(std::size_t(slot));
}

// local_field and remap_field_source of one procedural source at FX pixel `p`. G and H
// hold the pixel -> Field affine and the Field size; Noise children carry their own mapping
// and read their driven Offset, Scale X/Y and Rotation themselves (NoiseShaderControls).
std::string procedural_source(const Program& program, std::size_t j) {
  const auto& source = program.procedurals[j];
  const auto k = "[" + number(j) + "]";
  std::string s = "float procedural" + number(j) + "(float2 p) {\n  float2 q = float2(G" + k + ".x * p.x + G" + k +
      ".z * p.y + H" + k + ".x, G" + k + ".y * p.x + G" + k + ".w * p.y + H" + k + ".y), e = H" + k + ".zw;\n";
  using core::FieldKind;
  using core::FieldParameterSlot;
  // Parameters the source's own Field layers drive, read at this pixel. A Path reads its own in
  // its signal shader (skia_path_field_parameter.cpp).
  const auto read = [&](FieldParameterSlot slot) {
    return "float(" + parameter_child(j, slot) + ".eval(p).r)";
  };
  if (source.kind != FieldKind::path && source.kind != FieldKind::noise) {
    for (const auto& parameter : source.parameters) {
      if (source.kind == FieldKind::radial) s += "  e = float2(" + read(parameter.slot) + ");\n";
      else s += std::string("  e.") + (parameter.slot == FieldParameterSlot::size_x ? "x" : "y") + " = " + read(parameter.slot) + ";\n";
    }
  }
  s += "  float v = ";
  switch (source.kind) {
    case FieldKind::linear: s += "0.5 - q.x / e.x;\n"; break;
    case FieldKind::radial: s += "1.0 - length(q) / (max(e.x, e.y) * 0.5);\n"; break;
    case FieldKind::ellipse: s += "1.0 - 2.0 * length(q / e);\n"; break;
    case FieldKind::rectangle: s += "1.0 - 2.0 * max(abs(q.x / e.x), abs(q.y / e.y));\n"; break;
    case FieldKind::path: s += "float(P" + number(j) + ".eval(p).r);\n"; break;
    default: s += "float(N" + number(j) + ".eval(p).r);\n"; break;
  }
  s += "  v = clamp(v, 0.0, 1.0); if (K" + k + " != 0.0) v = 1.0 - v;\n";
  if (source.lut >= 0) s += "  v = lut_at(" + number(std::size_t(source.lut)) + ".0, v, Q[" + number(std::size_t(source.lut)) + "]);\n";
  s += "  return clamp(v, 0.0, 1.0);\n}\n";
  if (source.kind == FieldKind::path) {
    const auto id = number(j);
    // Blue marks Influence past Radius: a present zero that ignores the Field's Invert, as on the
    // CPU, where curve data is absent.
    s += "float2 path_value" + id + "(float2 p) { float4 c = P" + id + ".eval(p); "
         "return c.g > 0.0 ? float2(procedural" + id + "(p), c.g) : float2(0.0, c.b > 0.0 ? 1.0 : -1.0); }\n";
    s += "float2 path_mask" + id + "(float2 p) { return float2(procedural" + id + "(p) * float(P" + id + ".eval(p).g), 1.0); }\n";
  }
  return s;
}

std::string program_source(const Program& program) {
  const auto operands = program.operands.size(), rows = program.luts.size() / Program::kLutSize;
  const auto procedurals = program.procedurals.size();
  std::string s = "uniform shader ops; uniform shader lut;\n"
      "uniform float2 origin; uniform float2 texel; uniform float2 size; uniform float4 target; uniform float multiplier; uniform float offset;\n";
  for (std::size_t j = 0; j < procedurals; ++j)
    if (program.procedurals[j].kind == core::FieldKind::noise) s += "uniform shader N" + number(j) + ";\n";
    else if (program.procedurals[j].kind == core::FieldKind::path) s += "uniform shader P" + number(j) + ";\n";
  for (std::size_t j = 0; j < procedurals; ++j) {
    const auto& source = program.procedurals[j];
    if (source.kind == core::FieldKind::path || source.kind == core::FieldKind::noise || source.parameters.empty()) continue;
    for (const auto& parameter : source.parameters) s += "uniform shader " + parameter_child(j, parameter.slot) + ";\n";
  }
  if (procedurals) s += "uniform float4 G[" + number(procedurals) + "]; uniform float4 H[" + number(procedurals) +
      "]; uniform float K[" + number(procedurals) + "];\n";
  if (!program.layers.empty()) s += "uniform float P[" + number(program.layers.size() * 5) + "];\n";
  if (operands) s += "uniform float2 R[" + number(operands) + "];\n";
  if (program.iteration_sources) s += "uniform float2 I[" + number(program.iteration_sources) + "];\n";
  if (rows) s += "uniform float2 Q[" + number(rows) + "];\n";
  s += R"(
float keep(float x, float c) { return abs(x) < 3.0e38 ? x : c; }
float blend_mix(float c, float n, float t) { return keep(c + t * (n - c), c); }
float field_pow(float c, float o) {
  if (c >= 0.0) return pow(c, o);
  if (o != floor(o)) return 3.3e38;  // not finite on the CPU: keep() returns c
  float r = pow(-c, o);
  return mod(o, 2.0) == 0.0 ? r : -r;
}
float2 operand(float2 t, float row, float2 range) {
  float y = t.y + row * size.y, x = 2.0 * t.x - 0.5;
  float w = ops.eval(float2(x + 1.0, y)).a;
  return float2(range.x + range.y * ops.eval(float2(x, y)).a, w > 0.25 ? (w - 0.5) * 2.0 : -1.0);
}
// Per-pixel programs interpolate raster operands; the nearest texel decides absence.
float2 operand_at(float2 p, float row, float2 range) {
  float2 m = (p - origin) / texel - 0.5, i = floor(m), f = m - i;
  float2 a = clamp(i + 0.5, float2(0.5), size - 0.5), b = clamp(i + 1.5, float2(0.5), size - 0.5);
  float2 s0 = operand(a, row, range), s1 = operand(float2(b.x, a.y), row, range);
  float2 s2 = operand(float2(a.x, b.y), row, range), s3 = operand(b, row, range);
  float2 n = f.y < 0.5 ? (f.x < 0.5 ? s0 : s1) : (f.x < 0.5 ? s2 : s3);
  if (n.y < 0.0) return float2(0.0, -1.0);
  float4 w = float4((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y) *
      step(float4(0.0), float4(s0.y, s1.y, s2.y, s3.y));
  return float2(dot(w, float4(s0.x, s1.x, s2.x, s3.x)), dot(w, float4(s0.y, s1.y, s2.y, s3.y))) / (w.x + w.y + w.z + w.w);
}
float lut_at(float row, float x, float2 range) {
  float u = clamp(x, 0.0, 1.0) * )" + number(Program::kLutSize - 1) + R"(.0, i = floor(u);
  float a = lut.eval(float2(i + 0.5, row + 0.5)).a;
  float b = lut.eval(float2(min(i + 1.0, )" + number(Program::kLutSize - 1) + R"(.0) + 0.5, row + 0.5)).a;
  return range.x + range.y * mix(a, b, u - i);
}
)";
  for (std::size_t j = 0; j < procedurals; ++j) s += procedural_source(program, j);
  s += "float value_at(float2 t) {\n";
  emit_scope(s, program, -1, "r", "target.x");
  s += "float mw = ubr ? mr : clamp(mr, 0.0, 1.0);\n";
  s += std::string("float value = ") + (program.mask_only ? "target.x" : "vr") + ";\n";
  if (program.logarithmic)
    s += "float masked = exp(clamp(log(target.y) + (log(clamp(value, target.z, target.w)) - log(target.y)) * mw, "
         "log(target.z), log(target.w)));\n";
  else s += "float masked = target.y + (value - target.y) * mw;\n";
  s += R"(  return clamp(masked, target.z, target.w);
}
)";
  if (procedurals) return s + "float4 main(float2 p) { return float4(value_at(p) * multiplier + offset, 0, 0, 1); }\n";
  s += R"(float4 main(float2 p) {
  float2 m = (p - origin) / texel - 0.5, i = floor(m), f = m - i;
  float2 a = clamp(i + 0.5, float2(0.5), size - 0.5), b = clamp(i + 1.5, float2(0.5), size - 0.5);
  float v = mix(mix(value_at(a), value_at(float2(b.x, a.y)), f.x), mix(value_at(float2(a.x, b.y)), value_at(b), f.x), f.y);
  return float4(v * multiplier + offset, 0, 0, 1);
}
)";
  return s;
}

sk_sp<SkRuntimeEffect> program_effect(const Program& program) {
  struct Cache { std::unordered_map<std::string, sk_sp<SkRuntimeEffect>> effects; };
  auto& cache = render_caches().get<Cache>();
  const auto key = program.structure + (program.mask_only ? "|m" : "|v") + (program.logarithmic ? "l" : "n");
  if (const auto found = cache.effects.find(key); found != cache.effects.end()) return found->second;
  auto compiled = SkRuntimeEffect::MakeForShader(SkString(program_source(program).c_str()));
  if (!compiled.effect) std::fprintf(stderr, "FX Repeat Field shader: %s\n", compiled.errorText.c_str());
  // Shapes are few; drop all of them rather than growing without bound.
  if (cache.effects.size() >= 64) cache.effects.clear();
  return cache.effects[key] = std::move(compiled.effect);
}

// Alpha-only working-format planes (the proven Field map upload, skia_effect_parameter.cpp):
// values normalized per operand/LUT row; a Value weight is stored as 0.5 + w / 2, absent as 0.
struct Planes final {
  std::weak_ptr<const Program> owner;
  const Program* program{};
  sk_sp<SkImage> ops, lut;
  std::vector<SkV2> ranges, lut_ranges;
  std::size_t bytes{};
};
sk_sp<SkImage> alpha_plane(int width, int height, const std::vector<float>& alpha) {
  std::vector<SkColor4f> pixels(alpha.size());
  for (std::size_t i = 0; i < alpha.size(); ++i) pixels[i] = {0, 0, 0, alpha[i]};
  const auto info = SkImageInfo::Make(width, height, kRGBA_F32_SkColorType, kPremul_SkAlphaType);
  return working_raster_image(SkPixmap(info, pixels.data(), std::size_t(width) * sizeof(SkColor4f)));
}
const Planes* program_planes(const std::shared_ptr<const Program>& program) {
  struct Cache { std::array<Planes, 8> entries; std::size_t next{}; };
  auto& cache = render_caches().get<Cache>();
  for (const auto& entry : cache.entries)
    if (entry.program == program.get() && !entry.owner.expired()) return &entry;
  Planes planes{program, program.get()};
  const auto w = program->width, h = program->height;
  if (!program->operands.empty()) {
    std::vector<float> alpha(std::size_t(w) * 2 * h * program->operands.size());
    for (std::size_t j = 0; j < program->operands.size(); ++j) {
      const auto& operand = *program->operands[j];
      float low = 0, high = 0; bool any = false;
      for (std::size_t texel = 0; texel * 2 < operand.size(); ++texel) if (operand[texel * 2 + 1] >= 0) {
        low = any ? std::min(low, operand[texel * 2]) : operand[texel * 2];
        high = any ? std::max(high, operand[texel * 2]) : operand[texel * 2]; any = true;
      }
      const float extent = high > low ? high - low : 1.f;
      planes.ranges.push_back({low, high > low ? extent : 0.f});
      for (std::size_t y = 0; y < h; ++y) for (std::size_t x = 0; x < w; ++x) {
        const auto texel = y * w + x;
        auto* out = alpha.data() + ((j * h + y) * w + x) * 2;
        const float weight = operand[texel * 2 + 1];
        out[0] = weight < 0 ? 0.f : (operand[texel * 2] - low) / extent;
        out[1] = weight < 0 ? 0.f : 0.5f + 0.5f * std::clamp(weight, 0.f, 1.f);
      }
    }
    planes.ops = alpha_plane(int(w * 2), int(h * program->operands.size()), alpha);
    planes.bytes += alpha.size() * (sizeof(float) + sizeof(SkColor4f));
    if (!planes.ops) return nullptr;
  }
  if (const auto rows = program->luts.size() / Program::kLutSize) {
    std::vector<float> alpha(program->luts.size());
    for (std::size_t row = 0; row < rows; ++row) {
      const auto begin = program->luts.begin() + std::ptrdiff_t(row * Program::kLutSize);
      const auto [low, high] = std::minmax_element(begin, begin + Program::kLutSize);
      const float extent = *high > *low ? *high - *low : 1.f;
      planes.lut_ranges.push_back({*low, *high > *low ? extent : 0.f});
      for (std::size_t x = 0; x < Program::kLutSize; ++x) alpha[row * Program::kLutSize + x] = (begin[std::ptrdiff_t(x)] - *low) / extent;
    }
    planes.lut = alpha_plane(int(Program::kLutSize), int(rows), alpha);
    if (!planes.lut) return nullptr;
  }
  auto& slot = cache.entries[cache.next];
  cache.next = (cache.next + 1) % cache.entries.size();
  slot = std::move(planes);
  return &slot;
}
} // namespace

sk_sp<SkShader> field_pass_parameter_shader(const core::EvaluatedEffect::ParameterMap& map,
    core::Rect bounds, double scale, double multiplier, double offset) {
  const auto& program = map.pass_program;
  if (!program || program->width == 0 || program->height == 0 || map.pass >= program->passes)
    return SkShaders::Color(SkColor4f{float((program ? program->base : 0.0) * multiplier + offset), 0, 0, 1}, nullptr);
  const auto effect = program_effect(*program);
  const auto* planes = program_planes(program);
  if (!effect || !planes) return nullptr;
  SkRuntimeEffectBuilder builder(effect);
  const SkSamplingOptions nearest(SkFilterMode::kNearest);
  const auto clear = SkShaders::Color(SK_ColorTRANSPARENT);
  builder.child("ops") = planes->ops ? planes->ops->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, nearest) : clear;
  builder.child("lut") = planes->lut ? planes->lut->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, nearest) : clear;
  builder.uniform("origin") = SkV2{float((program->bounds.x - bounds.x) * scale), float((program->bounds.y - bounds.y) * scale)};
  builder.uniform("texel") = SkV2{float(program->bounds.width * scale / program->width),
                                  float(program->bounds.height * scale / program->height)};
  builder.uniform("size") = SkV2{float(program->width), float(program->height)};
  builder.uniform("target") = SkV4{float(program->base), float(program->neutral), float(program->minimum), float(program->maximum)};
  builder.uniform("multiplier") = float(multiplier);
  builder.uniform("offset") = float(offset);
  if (!program->layers.empty()) {
    std::vector<float> parameters;
    for (const auto& layer : program->layers)
      parameters.insert(parameters.end(), {layer.strength, layer.low, layer.high, layer.input_low, layer.input_high});
    builder.uniform("P").set(parameters.data(), int(parameters.size()));
  }
  if (!planes->ranges.empty()) builder.uniform("R").set(planes->ranges.data(), int(planes->ranges.size()));
  if (program->iteration_sources) {
    std::vector<SkV2> iterations;
    const auto* values = program->iterations.data() + std::size_t(map.pass) * program->iteration_sources * 2;
    for (std::uint32_t k = 0; k < program->iteration_sources; ++k) iterations.push_back({values[k * 2], values[k * 2 + 1]});
    builder.uniform("I").set(iterations.data(), int(iterations.size()));
  }
  if (!planes->lut_ranges.empty()) builder.uniform("Q").set(planes->lut_ranges.data(), int(planes->lut_ranges.size()));
  if (!program->procedurals.empty()) {
    if (scale <= 0) return nullptr;
    // FX pixels to owner-local coordinates, then each source's Field. Final quality keeps
    // every authored noise octave, as the CPU map does.
    const core::AffineTransform pixels{1 / scale, 0, 0, 1 / scale, bounds.x, bounds.y};
    std::vector<SkV4> affine, offset;
    std::vector<float> invert;
    for (std::size_t j = 0; j < program->procedurals.size(); ++j) {
      const auto& source = program->procedurals[j];
      const auto m = core::compose(source.owner_to_field, pixels);
      sk_sp<SkShader> path_radius, path_inner;
      NoiseShaderControls controls;
      for (const auto& parameter : source.parameters) {
        core::EvaluatedEffect::ParameterMap nested;
        nested.pass_program = parameter.program;
        nested.pass = 0;
        auto child = field_pass_parameter_shader(nested, bounds, scale, 1.0);
        if (!child) return nullptr;
        using Slot = core::FieldParameterSlot;
        switch (parameter.slot) {
          case Slot::path_radius: path_radius = std::move(child); break;
          case Slot::path_inner_radius: path_inner = std::move(child); break;
          case Slot::noise_offset_x: controls.offset_x = std::move(child); break;
          case Slot::noise_offset_y: controls.offset_y = std::move(child); break;
          case Slot::noise_scale_x: controls.scale_x = std::move(child); break;
          case Slot::noise_scale_y: controls.scale_y = std::move(child); break;
          case Slot::noise_rotation: controls.rotation = std::move(child); break;
          default: builder.child(parameter_child(j, parameter.slot).c_str()) = std::move(child); break;
        }
      }
      if (source.kind == core::FieldKind::noise) {
        auto signal = scalar_noise_shader(source.noise, m, core::EvaluationQuality::final, {1, 0}, {0, 1}, nullptr,
            controls.any() ? &controls : nullptr);
        if (!signal) return nullptr;
        builder.child(("N" + number(j)).c_str()) = std::move(signal);
      } else if (source.kind == core::FieldKind::path) {
        auto signal = path_field_signal_shader(source.path, source.path_channel, program->bounds, bounds, scale,
            std::move(path_radius), std::move(path_inner));
        if (!signal) return nullptr;
        builder.child(("P" + number(j)).c_str()) = std::move(signal);
      }
      affine.push_back({float(m.a), float(m.b), float(m.c), float(m.d)});
      offset.push_back({float(m.tx), float(m.ty), float(source.size.x), float(source.size.y)});
      invert.push_back(source.invert ? 1.f : 0.f);
    }
    builder.uniform("G").set(affine.data(), int(affine.size()));
    builder.uniform("H").set(offset.data(), int(offset.size()));
    builder.uniform("K").set(invert.data(), int(invert.size()));
  }
  return builder.makeShader();
}
} // namespace vecto::renderer::detail
