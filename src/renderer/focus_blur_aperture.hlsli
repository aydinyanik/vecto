// Focus Blur: an artwork aperture, the light of a source's bokeh.
//
// The kernel is an image A over the lens, not a gauge, so it may be concave, have holes
// or be disconnected. A source q reaches a pixel p through the lens point u = (p - q) / c
// (near and far mirror). The fit puts the centroid of the light at u = 0, so defocus never
// shifts the image, and the farthest lit texel at |u| = 1, so the iris's bounds on reach
// still hold. focus_blur_aperture.cpp measures both on the GPU and stores the chain.
//
// A cell of width S covers a patch of u of width S / r, so each pair reads A integrated
// over that patch: a mip chain blended by footprint. Every level integrates A exactly,
// and a C1 bump around each texel integrates to its area, so a source's total does not
// depend on its radius; the lookup is C1 in radius and position. The total is the
// chain's own top level: mass = r^2 * area.
//
// Colour is per channel, as in Lens Blur: each channel's kernel is scaled to the same
// total, so an aperture shapes and separates the channels but never tints the image, and
// a flat field stays flat. A channel without light uses the luminance kernel instead of
// staying sharp. White artwork reads one channel, at one channel's cost.
//
// A has no inradius to weigh levels by. A fixed gain stands in, independent of the
// artwork, so a changing artwork never moves sources between levels: the shape's
// finest visible feature follows the gather's density, softening rather than aliasing.
//
// Atlas, RGB light: level 0 at (0, 0), level k >= 1 at (EDGE, EDGE - 2 EDGE / 2^k). In the
// free row (EDGE - 1), from x = EDGE: the squared fit radius and largest channel difference,
// then luminance's mean and first moments.
static const uint APERTURE_EDGE = 256;         // kFocusBlurApertureEdge
static const uint APERTURE_TOP = 8;            // log2(APERTURE_EDGE)
static const uint APERTURE_ROW_BYTES = 6144;   // kFocusBlurApertureRowBytes
static const float APERTURE_GAIN = 2.0;        // cells across a radius, against a round lens
// Footprint to texel size: a level's texels are at most 2^(1 + bias) footprints wide.
static const float APERTURE_LOD_BIAS = -0.5;
// A texel reaches 1.5 texels past a lit point, so the kernel ends this many footprints
// past the fit radius. A footprint is at most the cell's span, which keeps the kernel's end
// inside the candidate search: its span * gain plus half a span and a pixel.
static const float APERTURE_TAIL = 2.13;
static const float3 APERTURE_LUMINANCE = float3(0.2126, 0.7152, 0.0722);
// Channel difference over mean luminance below which artwork counts as white.
static const float APERTURE_WHITE = 1e-3;
// A channel's share of the luminance over which its kernel fades in from the luminance kernel.
static const float APERTURE_EMPTY_CHANNEL = 0.02;

static bool gAperture;
static float2 gApertureCentre;  // the light's centroid, level 0 texels
static float gApertureScale;    // level 0 texels per lens radius
static float gApertureArea;     // integral of A over the lens, in lens radii squared
static bool gApertureColor;     // the channels differ
static float3 gApertureGain;    // scales each channel to the luminance's total
static float3 gApertureShare;   // 0: the channel uses the luminance kernel

// Byte address of a texel, or false off the level.
bool apertureAddress(uint level, int2 texel, out uint address) {
  address = 0;
  int size = int(APERTURE_EDGE >> level);
  if (any(texel < 0) || any(texel >= size)) return false;
  uint2 at = uint2(texel);
  if (level != 0) at += uint2(APERTURE_EDGE, APERTURE_EDGE - ((2u * APERTURE_EDGE) >> level));
  uint row = lensBBottomUp != 0 ? APERTURE_EDGE - 1 - at.y : at.y;
  uint iris = (lensMaps & 2) != 0 ? (height * lensRowBytes() + 511) & ~511u : 0u;
  address = lensOffset + 2 * lensMapBytes() + iris + row * APERTURE_ROW_BYTES + at.x * 16;
  return true;
}

float apertureTexel(uint level, int2 texel) {
  uint address;
  return apertureAddress(level, texel, address) ? asfloat(storage.Load(address)) : 0.0;
}

float3 apertureColorTexel(uint level, int2 texel) {
  uint address;
  return apertureAddress(level, texel, address) ? asfloat(storage.Load3(address)) : float3(0.0, 0.0, 0.0);
}

// Position of `x` among a level's texels: the base texel and C1 blend weights.
float2 apertureWeights(uint level, float2 x, out int2 base) {
  float2 t = x / float(1u << level) - 0.5;
  float2 whole = floor(t);
  float2 f = t - whole;
  base = int2(whole);
  return f * f * (3.0 - 2.0 * f);
}

float apertureLevel(uint level, float2 x) {
  int2 b;
  float2 f = apertureWeights(level, x, b);
  float top = lerp(apertureTexel(level, b), apertureTexel(level, b + int2(1, 0)), f.x);
  float low = lerp(apertureTexel(level, b + int2(0, 1)), apertureTexel(level, b + int2(1, 1)), f.x);
  return lerp(top, low, f.y);
}

float3 apertureColorLevel(uint level, float2 x) {
  int2 b;
  float2 f = apertureWeights(level, x, b);
  float3 top = lerp(apertureColorTexel(level, b), apertureColorTexel(level, b + int2(1, 0)), f.x);
  float3 low = lerp(apertureColorTexel(level, b + int2(0, 1)), apertureColorTexel(level, b + int2(1, 1)), f.x);
  return lerp(top, low, f.y);
}

// The kernel per channel at lens point `u` (lens radii), integrated over a patch
// `footprint` lens radii wide. White artwork returns its one channel in all three.
float3 apertureKernel(float2 u, float footprint) {
  float2 x = gApertureCentre + u * gApertureScale;
  float texels = footprint * gApertureScale;
  float lod = clamp(log2(max(texels, 1e-6)) + APERTURE_LOD_BIAS, 0.0, float(APERTURE_TOP));
  uint low = uint(lod);
  float blend = smoothUnit(lod - float(low));
  if (!gApertureColor) {
    float value = apertureLevel(low, x);
    if (blend > 0.0) value = lerp(value, apertureLevel(low + 1, x), blend);
    return value.xxx;
  }
  float3 light = apertureColorLevel(low, x);
  if (blend > 0.0) light = lerp(light, apertureColorLevel(low + 1, x), blend);
  return lerp(dot(light, APERTURE_LUMINANCE).xxx, light * gApertureGain, gApertureShare);
}

// Rotation and Aspect shape an artwork too; Blades and Curvature do nothing. Its g is the
// radius after undoing Aspect, so irisMissesTile holds; the gain is only for levels.
Iris makeApertureIris(float rotationDegrees, float aspect) {
  Iris iris = makeIris(0.0, 1.0, 0.0, aspect);
  float angle = rotationDegrees * PI / 180.0;
  iris.cosine = cos(angle);
  iris.sine = sin(angle);
  iris.gain *= APERTURE_GAIN;
  return iris;
}

// The lens point of offset `o` (mirrored already) from a source of radius r.
float2 apertureLensPoint(Iris iris, float2 o, float r) {
  float2 x = o / iris.squeeze;
  return float2(iris.cosine * x.x + iris.sine * x.y, iris.cosine * x.y - iris.sine * x.x) / r;
}

// After prepareIris. An image without light (all black) leaves the iris in charge.
void prepareAperture() {
  gAperture = false;
  if ((lensMaps & 4) == 0) return;
  uint iris = (lensMaps & 2) != 0 ? (height * lensRowBytes() + 511) & ~511u : 0u;
  uint base = lensOffset + 2 * lensMapBytes() + iris;
  uint row = (lensBBottomUp != 0 ? 0u : APERTURE_EDGE - 1) * APERTURE_ROW_BYTES;
  float2 fit = asfloat(storage.Load2(base + row + APERTURE_EDGE * 16));
  float3 m = asfloat(storage.Load3(base + row + (APERTURE_EDGE + 1) * 16));
  float radius = sqrt(max(fit.x, 0.0));
  if (!(m.x > 0.0) || !(radius > 0.0)) return;
  gAperture = true;
  gApertureCentre = m.yz / m.x * float(APERTURE_EDGE);
  gApertureScale = radius;
  gApertureArea = m.x * float(APERTURE_EDGE) * float(APERTURE_EDGE) / (radius * radius);
  gApertureColor = fit.y > APERTURE_WHITE * m.x;
  if (gApertureColor) {
    // The top level holds each channel's mean.
    uint top = (lensBBottomUp != 0 ? 1u : APERTURE_EDGE - 2) * APERTURE_ROW_BYTES;
    float3 means = asfloat(storage.Load3(base + top + APERTURE_EDGE * 16));
    gApertureGain = m.x / max(means, 1e-12);
    gApertureShare = saturate(means / (APERTURE_EMPTY_CHANNEL * m.x));
    gApertureShare = gApertureShare * gApertureShare * (3.0 - 2.0 * gApertureShare);
  }
  gIrisRound = false;
  gUniformIris = makeApertureIris(irisRotation, irisAspect);
  if ((lensMaps & 2) != 0) {
    gIrisGains = float2(APERTURE_GAIN, APERTURE_GAIN / IRIS_MINIMUM_ASPECT);
  } else {
    gIrisGains = gUniformIris.gain.xx;
  }
}
