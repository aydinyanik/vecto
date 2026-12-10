#pragma once
// The byte stream between Vecto and vecto-depth-worker.
//
// To the worker:    kDepthAiFrameTag + RGB8 frame, repeated, then kDepthAiEndTag.
// From the worker:  kDepthAiDeviceTag + text when the device is chosen or changes,
//                   kDepthAiDepthTag + float32 frame for each finished frame in order,
//                   then kDepthAiDoneTag, or kDepthAiErrorTag + text on failure.
// Text is a little-endian uint32 byte count followed by UTF-8.
#include "vecto/core/depth_ai_analysis.hpp"
#include "vecto/core/dense_matcher.hpp"
#include "vecto/core/feature_matcher.hpp"
#include <cstddef>
#include <cstdint>

namespace vecto::application {
inline constexpr std::size_t kDepthAiPixels = core::kDepthAiInputWidth * core::kDepthAiInputHeight;
inline constexpr std::size_t kDepthAiFrameBytes = kDepthAiPixels * 3;
inline constexpr std::size_t kDepthAiDepthBytes = kDepthAiPixels * sizeof(float);
inline constexpr std::uint32_t kDepthAiMaxTextBytes = 4096;

inline constexpr std::uint8_t kDepthAiFrameTag = 'F';
inline constexpr std::uint8_t kDepthAiEndTag = 'E';
inline constexpr std::uint8_t kDepthAiDeviceTag = 'V';
inline constexpr std::uint8_t kDepthAiDepthTag = 'D';
inline constexpr std::uint8_t kDepthAiDoneTag = 'Z';
inline constexpr std::uint8_t kDepthAiErrorTag = 'X';

// Multi-view depth (vecto-depth-worker --vggt), one window at a time over one model session.
// To the worker:    kVggtWindowTag, uint32 count, uint32 width, uint32 height, then `count`
//                   RGB8 frames of width * height pixels; kDepthAiEndTag closes the worker.
// From the worker:  per frame kVggtResultTag, 13 float64 (world -> camera rotation row-major 9,
//                   translation 3, focal in input pixels 1), float32 depth[width * height],
//                   float32 confidence[width * height]; then kDepthAiDoneTag. Device and error
//                   text as above; the worker exits after an error.
// All numbers are little-endian.
inline constexpr std::uint8_t kVggtWindowTag = 'W';
inline constexpr std::uint8_t kVggtResultTag = 'P';
inline constexpr std::uint32_t kVggtMaxWindow = 32;
inline constexpr std::size_t kVggtCameraValues = 13;

// Dense matching (vecto-depth-worker --roma), one frame pair at a time over one model session.
// To the worker:    kRomaPairTag, then frames A and B, each kRomaFrameBytes of RGB8 at
//                   core::kDenseMatcherSide square (row-major, three bytes per pixel);
//                   kDepthAiEndTag closes the worker.
// From the worker:  kRomaResultTag, then float32 warp_ab[cells * 2], warp_ba[cells * 2],
//                   overlap_ab[cells], precision_ab[cells * 3] (core::DenseMatchField's layout,
//                   kRomaResultBytes in all). Device and error text as above; the worker exits
//                   after an error. All numbers are little-endian.
inline constexpr std::uint8_t kRomaPairTag = 'M';
inline constexpr std::uint8_t kRomaResultTag = 'R';
inline constexpr std::size_t kRomaFrameBytes = core::kDenseMatcherCells * 3;
inline constexpr std::size_t kRomaResultValues = core::kDenseMatcherCells * (2 + 2 + 1 + 3);
inline constexpr std::size_t kRomaResultBytes = kRomaResultValues * sizeof(float);

// Feature matching (vecto-depth-worker --aliked), one request at a time over two model sessions.
// To the worker:    kFeatureExtractTag, uint32 width, uint32 height, uint32 max keypoints, then
//                   RGB8[width * height * 3]; or kFeatureMatchTag, then sets A and B, each uint32
//                   width, uint32 height, uint32 count, float32 positions[count * 2],
//                   float32 descriptors[count * core::kFeatureDescriptorSize];
//                   kDepthAiEndTag closes the worker.
// From the worker:  kFeatureSetTag, uint32 count, float32 positions[count * 2] (frame pixels,
//                   pixel centres at +0.5), float32 scores[count], float32 descriptors[count *
//                   core::kFeatureDescriptorSize]; or kFeatureMatchesTag, uint32 count, then per
//                   match uint32 index in A, uint32 index in B, float32 score. Device and error
//                   text as above; the worker exits after an error. All numbers are little-endian.
inline constexpr std::uint8_t kFeatureExtractTag = 'K';
inline constexpr std::uint8_t kFeatureMatchTag = 'L';
inline constexpr std::uint8_t kFeatureSetTag = 'k';
inline constexpr std::uint8_t kFeatureMatchesTag = 'l';
inline constexpr std::uint32_t kFeatureMaxSide = 8192;
inline constexpr std::uint32_t kFeatureMaxKeypoints = 16384;

// Speech (vecto-depth-worker --kokoro), one phrase at a time over one model session.
// To the worker:    kVoiceSpeakTag, uint32 count (1..kVoiceMaxPhonemes), int64 phoneme ids[count]
//                   (without padding), float32 style[kVoiceStyleSize], float32 speed;
//                   kDepthAiEndTag closes the worker.
// From the worker:  kVoiceSamplesTag, uint32 count (at most kVoiceMaxSamples), float32 samples[count]
//                   (mono, 24 kHz). Device and error text as above; the worker exits after an error.
// All numbers are little-endian.
inline constexpr std::uint8_t kVoiceSpeakTag = 'T';
inline constexpr std::uint8_t kVoiceSamplesTag = 't';
inline constexpr std::uint32_t kVoiceMaxPhonemes = 510;
inline constexpr std::size_t kVoiceStyleSize = 256;
inline constexpr std::uint32_t kVoiceMaxSamples = 24000 * 120;
} // namespace vecto::application
