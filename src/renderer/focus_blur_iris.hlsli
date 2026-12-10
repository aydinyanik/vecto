// Focus Blur: the iris shape (Blades, Curvature, Rotation, Aspect).
//
// The iris is a convex region inside the unit lens disc, described by its gauge g:
// homogeneous of degree 1, so the footprint at radius r is { o : g(o) <= r } and every
// level set of g is the same shape scaled. Two bounds follow for |o| and g(o):
//
//   |o| <= g(o) <= gain |o|     gain = 1 / inradius, also the largest |grad g|
//
// Inside the unit disc, |o| <= g(o) holds, so the round lens's bounds on reach stay
// valid. A smoothstep ramp of width w in g is therefore at least w / gain wide along the
// edge normal, whatever the shape, and because it depends on g alone its summed mass has
// a closed form (irisMass). Sides are circular arcs through the corners of the regular
// polygon: straight at Curvature 0, the exact unit circle at Curvature 1, always convex.
// Aspect narrows one axis and never widens the other, so the iris stays in the disc.
//
// Lens parameters enter through continuous functions; only Blades is discrete.
struct Iris {
  float sides;     // 0: no corners
  float cosine;    // Rotation
  float sine;
  float2 squeeze;  // Aspect: scale per image axis, at most 1
  float apothem;   // polygon's distance to a side's middle, cos(pi / sides)
  float middle;    // arc's distance at a side's middle
  float centre;    // arc centre along the side's axis, <= 0; 0 for a straight side
  float area;      // of { g <= 1 }
  float gain;      // upper bound of |grad g|
};

static const float IRIS_MINIMUM_ASPECT = 0.25;  // kFocusBlurParameters
static const float IRIS_MAXIMUM_BLADES = 16.0;
// A side's middle is at least cos(pi / 3) from the centre, and Aspect narrows it further.
static const float IRIS_MAXIMUM_GAIN = 2.0 / IRIS_MINIMUM_ASPECT;
static const float IRIS_STRAIGHT = 1e-4;  // Curvature below which an arc is its chord

Iris makeIris(float blades, float curvature, float rotationDegrees, float aspect) {
  Iris iris;
  aspect = clamp(aspect, IRIS_MINIMUM_ASPECT, 1.0 / IRIS_MINIMUM_ASPECT);
  iris.squeeze = float2(min(aspect, 1.0), min(1.0 / aspect, 1.0));
  iris.sides = 0.0;
  iris.cosine = 1.0;
  iris.sine = 0.0;
  iris.apothem = 1.0;
  iris.middle = 1.0;
  iris.centre = 0.0;
  float unitArea = PI;
  float inner = 1.0;
  float k = saturate(curvature);
  float n = min(round(blades), IRIS_MAXIMUM_BLADES);
  if (n >= 3.0 && k < 1.0) {
    float halfSector = PI / n;
    float a = cos(halfSector), s = sin(halfSector);
    float m = lerp(a, 1.0, k);
    float angle = rotationDegrees * PI / 180.0;
    iris.sides = n;
    iris.cosine = cos(angle);
    iris.sine = sin(angle);
    iris.apothem = a;
    iris.middle = m;
    inner = m;
    unitArea = n * s * a;
    if (k > IRIS_STRAIGHT) {
      // The circle through both corners and the middle: h = (m^2 - 1) / (2 (m - a)),
      // written so that 1 - a cancels. R is at least 1, so the arc stays in the disc.
      float h = -(1.0 - k) * (1.0 + m) / (2.0 * k);
      float R = m - h;
      float alpha = asin(min(s / R, 1.0));
      float alpha2 = alpha * alpha;
      // Segment area R^2 (alpha - sin alpha cos alpha); the series avoids the cancellation.
      float segment = alpha < 0.3 ? alpha * alpha2 * (2.0 / 3.0 - alpha2 * (2.0 / 15.0 - alpha2 * 4.0 / 315.0))
                                  : alpha - sin(alpha) * cos(alpha);
      iris.centre = h;
      unitArea += n * R * R * segment;
    }
  }
  float narrowed = iris.squeeze.x * iris.squeeze.y;
  iris.area = unitArea * narrowed;
  iris.gain = 1.0 / (inner * narrowed);
  return iris;
}

// g(o): o in pixels from the source, mirrored already for a near source.
float irisGauge(Iris iris, float2 o) {
  float2 x = o / iris.squeeze;
  float distance = length(x);
  if (iris.sides == 0.0 || distance <= 0.0) return distance;
  // Rotation 0 has a corner pointing up the image (y runs down).
  float2 t = float2(iris.cosine * x.x + iris.sine * x.y, iris.cosine * x.y - iris.sine * x.x);
  float sector = 2.0 * PI / iris.sides;
  float theta = atan2(t.x, -t.y);
  float c = cos(theta - sector * (floor(theta / sector) + 0.5));
  if (iris.centre == 0.0) return distance * c / iris.apothem;
  // The ray at angle phi from the side's middle meets the arc at rho, the positive root
  // of rho^2 - 2 h cos(phi) rho + q = 0; this form stays stable for a large |h|.
  float h = iris.centre;
  float q = iris.middle * (2.0 * h - iris.middle);
  return distance * (h * c - sqrt(h * h * c * c - q)) / q;
}

// True when g >= limit at every pixel centre of the tile, so a source at `position`
// with this limit reaches nothing there. Exact in the sense that it only proves zeros:
// g bounds the distance after undoing Aspect, and each side's tangent is a supporting
// line, n . x <= middle g, because the iris is convex.
bool irisMissesTile(Iris iris, float2 position, float2 tileLo, float2 tileHi, float mirror, float limit) {
  float2 o = (0.5 * (tileLo + tileHi) - position) * mirror;
  float2 half = 0.5 * (tileHi - tileLo) - 0.5;
  if (length(max(abs(o) - half, 0.0) / iris.squeeze) >= limit) return true;
  if (iris.sides == 0.0) return false;
  float2 x = o / iris.squeeze;
  float2 t = float2(iris.cosine * x.x + iris.sine * x.y, iris.cosine * x.y - iris.sine * x.x);
  float sector = 2.0 * PI / iris.sides;
  float phi = sector * (floor(atan2(t.x, -t.y) / sector) + 0.5);
  float2 facing = float2(sin(phi), -cos(phi));
  float2 normal = float2(iris.cosine * facing.x - iris.sine * facing.y, iris.sine * facing.x + iris.cosine * facing.y);
  return dot(normal, x) - dot(abs(normal), half / iris.squeeze) >= iris.middle * limit;
}

// Integral of the smoothstep ramp of width `ramp` around g = r over the plane: the
// source's total before normalisation. A ramp wider than 2 r is cut off at g = 0.
float irisMass(Iris iris, float r, float ramp) {
  float y = r / ramp + 0.5;
  if (y >= 1.0) return iris.area * (r * r + ramp * ramp / 20.0);
  float y3 = y * y * y, y4 = y3 * y, y5 = y4 * y;
  return 2.0 * iris.area * ramp * ((r + 0.5 * ramp) * (y3 - 0.5 * y4) - ramp * (0.75 * y4 - 0.4 * y5));
}

// Blades, Curvature, Rotation, Aspect at a pixel, with an iris map. Every lens map is
// drawn on the same kind of surface, so map B's orientation word holds for this one.
float4 irisMapAt(uint2 p) {
  return asfloat(storage.Load4(lensOffset + 2 * lensMapBytes() + imageRow(p.y, lensBBottomUp) * lensRowBytes() + p.x * 16));
}

// This invocation's iris state; prepareIris sets it once before anything reads it.
static Iris gUniformIris;
static bool gIrisRound;
static float2 gIrisGains;  // smallest and largest gain over the image
static float2 gIrisReach;  // largest extent per image axis over the image, at radius 1

void prepareIris() {
  gUniformIris = makeIris(float((lensMaps >> 8) & 255u), bladeCurvature, irisRotation, irisAspect);
  if ((lensMaps & 2) != 0) {
    gIrisRound = false;
    gIrisGains = float2(1.0, IRIS_MAXIMUM_GAIN);
    gIrisReach = float2(1.0, 1.0);
    return;
  }
  gIrisRound = gUniformIris.sides == 0.0 && gUniformIris.squeeze.x == 1.0 && gUniformIris.squeeze.y == 1.0;
  gIrisGains = gUniformIris.gain.xx;
  gIrisReach = gUniformIris.squeeze;
}
