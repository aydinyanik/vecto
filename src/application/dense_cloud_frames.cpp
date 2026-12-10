#include "dense_cloud_frames.hpp"

#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_analysis.hpp"
#include "vecto/core/optical_flow_estimation.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace vecto::core {
namespace {
std::uint8_t to_byte(float value) {
  return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.f, 1.f) * 255.f));
}

float srgb_encode(float linear) {
  const float value = std::clamp(linear, 0.f, 1.f);
  return value <= .0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.f / 2.4f) - .055f;
}

void put_float(std::string& bytes, float value) {
  const auto bits = std::bit_cast<std::uint32_t>(value);
  for (int shift = 0; shift < 32; shift += 8) bytes.push_back(static_cast<char>((bits >> shift) & 0xFF));
}
}  // namespace

std::vector<AreaTaps> area_taps(std::uint32_t source, std::uint32_t target) {
  std::vector<AreaTaps> taps(target);
  const double step = double(source) / target;
  for (std::uint32_t i = 0; i < target; ++i) {
    const double begin = i * step;
    const double end = std::min(double(source), (i + 1) * step);
    taps[i].first = static_cast<std::uint32_t>(begin);
    for (auto s = taps[i].first; double(s) < end; ++s) {
      const double covered = std::min(end, double(s) + 1) - std::max(begin, double(s));
      taps[i].weights.push_back(static_cast<float>(covered / step));
    }
  }
  return taps;
}

DenseCloudFrame dense_cloud_frame(const ImagePixels& pixels, std::uint32_t width, std::uint32_t height, bool color) {
  DenseCloudFrame frame;
  auto luma = std::make_shared<OpticalFlowLuma>();
  luma->width = width;
  luma->height = height;
  luma->bytes.resize(std::size_t(width) * height);

  const auto carried = optical_flow_carried_luma(pixels);
  const bool use_carried = carried.bytes && carried.width == pixels.width && carried.height == pixels.height;
  if (use_carried) {
    const auto columns = area_taps(carried.width, width);
    const auto rows = area_taps(carried.height, height);
    parallel_work(height, std::size_t(carried.width) * carried.height, [&](std::size_t y) {
      for (std::uint32_t x = 0; x < width; ++x) {
        float sum{};
        for (std::size_t r = 0; r < rows[y].weights.size(); ++r) {
          const auto* row = carried.bytes + std::size_t(rows[y].first + r) * carried.width + columns[x].first;
          float line{};
          for (std::size_t c = 0; c < columns[x].weights.size(); ++c) line += float(row[c]) * columns[x].weights[c];
          sum += line * rows[y].weights[r];
        }
        luma->bytes[y * width + x] = static_cast<std::uint8_t>(std::lround(std::clamp(sum, 0.f, 255.f)));
      }
    });
  }

  if (color) frame.rgb.resize(std::size_t(width) * height * 3);
  bool colored = !color;
  if (color && pixels.half_rgba.empty() && pixels.orientation == 1) {
    // A decoded video frame gives its colour from its own planes: asking it for working pixels
    // would decode it a second time, which costs seconds per frame on large footage.
    const auto* carrier = dynamic_cast<const ReducedColorCarrier*>(pixels.external.get());
    colored = carrier && carrier->reduced_srgb(pixels.width, pixels.height, width, height, frame.rgb);
  }

  if (!use_carried || !colored) {
    // Host video frames keep their planes; their working pixels are made on request.
    std::shared_ptr<const ImagePixels> converted;
    const ImagePixels* working = &pixels;
    if (working->half_rgba.empty() && working->external) {
      converted = working->external->cpu_pixels();
      working = converted.get();
    }
    if (!working || working->half_rgba.size() != std::size_t(working->width) * working->height || !working->width)
      throw std::runtime_error("Dense Point Cloud could not read a frame's pixels");

    const auto columns = area_taps(working->width, width);
    const auto rows = area_taps(working->height, height);
    parallel_work(height, std::size_t(working->width) * working->height * 4, [&](std::size_t y) {
      for (std::uint32_t x = 0; x < width; ++x) {
        // Premultiplied linear sRGB averages correctly; the colour is unpremultiplied afterwards.
        float sum[4]{};
        for (std::size_t r = 0; r < rows[y].weights.size(); ++r) {
          const auto* row = working->half_rgba.data() + std::size_t(rows[y].first + r) * working->width + columns[x].first;
          for (std::size_t c = 0; c < columns[x].weights.size(); ++c) {
            const auto value = half_to_float_pixel(row[c]);
            const float weight = columns[x].weights[c] * rows[y].weights[r];
            for (int channel = 0; channel < 4; ++channel) sum[channel] += value[channel] * weight;
          }
        }
        const float alpha = sum[3] > 1e-6f ? sum[3] : 1.f;
        const float red = sum[0] / alpha, green = sum[1] / alpha, blue = sum[2] / alpha;
        const std::size_t pixel = y * width + x;
        if (!use_carried) {
          const float luminance = .2126f * red + .7152f * green + .0722f * blue;
          luma->bytes[pixel] = to_byte(std::sqrt(std::clamp(luminance, 0.f, 1.f)));
        }
        if (!colored) {
          frame.rgb[pixel * 3] = to_byte(srgb_encode(red));
          frame.rgb[pixel * 3 + 1] = to_byte(srgb_encode(green));
          frame.rgb[pixel * 3 + 2] = to_byte(srgb_encode(blue));
        }
      }
    });
  }
  frame.luma = std::move(luma);
  return frame;
}

std::filesystem::path write_dense_cloud_ply(const std::filesystem::path& folder, const DenseCloud& cloud,
    const SceneFrame& scene) {
  // The 3D Gaussian Splatting layout the splat reader expects: log scale, logit opacity,
  // colour = 0.5 + 0.2820948 * f_dc, an unrotated (isotropic) splat. `nx ny nz` carry the measured
  // surface normal (trainers leave zeros there), which the reader keeps for relighting and meshing.
  constexpr float kHarmonic = 0.28209479177387814f;
  constexpr float kOpacity = 3.8918203f;  // logit(0.98)
  constexpr double kRadius = .6;
  std::string bytes = "ply\nformat binary_little_endian 1.0\nelement vertex " + std::to_string(cloud.points.size()) + "\n";
  for (const char* name : {"x", "y", "z", "nx", "ny", "nz", "f_dc_0", "f_dc_1", "f_dc_2", "opacity",
                           "scale_0", "scale_1", "scale_2", "rot_0", "rot_1", "rot_2", "rot_3"}) {
    bytes += "property float ";
    bytes += name;
    bytes += '\n';
  }
  bytes += "end_header\n";
  bytes.reserve(bytes.size() + cloud.points.size() * 68);
  for (const auto& point : cloud.points) {
    const auto placed = scene_point(scene, {point.position[0], point.position[1], point.position[2]});
    for (const double axis : placed) put_float(bytes, static_cast<float>(axis));
    auto normal = scene_direction(scene, {point.normal[0], point.normal[1], point.normal[2]});
    const double length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
    for (const double axis : normal) put_float(bytes, length > 0 ? static_cast<float>(axis / length) : 0.f);
    for (const auto channel : point.color) put_float(bytes, (float(channel) / 255.f - .5f) / kHarmonic);
    put_float(bytes, kOpacity);
    const auto scale = static_cast<float>(std::log(kRadius * double(point.spacing) * scene.scale));
    for (int axis = 0; axis < 3; ++axis) put_float(bytes, scale);
    put_float(bytes, 1);
    for (int axis = 0; axis < 3; ++axis) put_float(bytes, 0);
  }

  // FNV-1a over the content: equal clouds share one file name.
  std::uint64_t digest = 0xCBF29CE484222325ull;
  for (const char byte : bytes) digest = (digest ^ static_cast<std::uint8_t>(byte)) * 0x100000001B3ull;
  char text[17]{};
  std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(digest));

  std::filesystem::create_directories(folder);
  const auto file = folder / (std::string("point-cloud-") + text + ".ply");
  auto partial = file;
  partial += ".partial";
  {
    std::ofstream stream(partial, std::ios::binary | std::ios::trunc);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!stream) throw std::runtime_error("Could not write the point cloud file");
  }
  std::filesystem::rename(partial, file);
  return file;
}
}  // namespace vecto::core
