#pragma once
// Data images in an object graph's image part (docs/features/procedural-materials.md, section
// 14): numbers, not working color. Between nodes they travel in the normal four-channel
// working surfaces, opaque, with the number in every color channel; kept results are stored
// as one channel where the backend renders and samples a one-channel format.

#include "include/core/SkImageInfo.h"
#include "include/core/SkRefCnt.h"

class SkCanvas;
class SkImage;
class SkSurface;

namespace vecto::core {
struct EvaluatedEffect;
}  // namespace vecto::core

namespace vecto::renderer {
struct SceneDrawMetrics;
}  // namespace vecto::renderer

namespace vecto::renderer::detail {

class StageSurfaces;

// How a Data source's drawing becomes numbers: through its encoded luminance (a fill that looks
// 50 % grey gives 0.5), or its first channel as is (Object Image Alpha already holds the value).
enum class DataConversion { encoded_luminance, value };

// Replaces `current`'s Color drawing with the opaque Data image `conversion` gives across the
// whole raster; transparent areas become 0. False when no surface could be made.
bool convert_to_data(sk_sp<SkSurface>& current, StageSurfaces& surfaces, DataConversion conversion);

// Replaces `current` with its Data image shown as encoded grey, so what you see is the number.
// `from_color`: `current` is a Color image reaching a Data output, read through its encoded
// luminance first. `rgb` (a Data RGB output, MAT-005e): three numbers, shown as encoded color,
// and a Color image reaches it through its encoded channels (no luminance). `values` (a channel
// render): the numbers themselves stay in the working channels, opaque, so the file holds them
// with no color transform; a Data image is left as it is. False when no surface could be made.
bool show_data(sk_sp<SkSurface>& current, StageSurfaces& surfaces, bool from_color, bool rgb = false,
               bool values = false);

// `image` as a step of the other interpretation reads it (section 14.4): a Color image reaching
// a Data step through its encoded luminance (`to_data`), a Data image reaching a Color step
// as encoded grey. Null when no surface could be made.
[[nodiscard]] sk_sp<SkImage> reinterpret_image(const sk_sp<SkImage>& image, StageSurfaces& surfaces, bool to_data);

// `effect` as it runs on Data numbers: FX whose math assumes light use their linear setting
// (Blur Color Space). `effect` itself when nothing changes, otherwise a copy in `scratch`.
// The caller also runs the step under a linear BlendModeSpaceScope.
[[nodiscard]] const core::EvaluatedEffect& data_effect_view(const core::EvaluatedEffect& effect,
                                                            core::EvaluatedEffect& scratch);

// The one-channel type Data images are stored in on `like`'s backend at `bits` (8 or 16):
// R8 unorm, else R16 float (the working image's half floats, unchanged); kUnknown when the
// backend renders or samples neither, and Data stays four-channel. The check reads the
// backend's own format support (maxSurfaceSampleCountForColorType, colorTypeSupportedAsImage).
[[nodiscard]] SkColorType data_storage_type(SkSurface& like, int bits);

// `image` (a Data image in working channels) stored as one channel at `bits`; `image` itself
// when the backend has no one-channel format. The values do not change, except that 8 bits
// round to 1/255 within 0..1.
[[nodiscard]] sk_sp<SkImage> narrow_data_image(SkSurface& like, const sk_sp<SkImage>& image, int bits,
                                               SceneDrawMetrics& metrics);

// Whether `image` is a one-channel Data image.
[[nodiscard]] bool single_channel_data_image(const SkImage& image);

// Draws kept result `image` at (x, y): a one-channel Data image is expanded to opaque working
// channels, everything else is drawn as it is.
void draw_kept_image(SkCanvas& canvas, const sk_sp<SkImage>& image, float x, float y);

}  // namespace vecto::renderer::detail
