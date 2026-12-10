// Exact local thickness kernels (docs/features/thickness.md): shared data layout
// and analytic helpers, mirroring src/evaluation/thickness_medial.cpp in float.
// Records are maximal-disk families (medial branches); thickness at p is
// 2 * max radius over every recorded disk that contains p.
struct Edge { vec2 a, b; uint previous, next, pad0, pad1; };
layout(std430, binding=0) readonly restrict buffer Edges { Edge edges[]; };
layout(std430, binding=1) restrict buffer Records { vec4 records[]; };
layout(std430, binding=2) restrict buffer Pieces { uvec4 pieces[]; };
layout(std430, binding=3) restrict buffer Sorted { uvec4 sorted[]; };
layout(std430, binding=4) coherent restrict buffer Counters { uint counters[]; };
// Gather query: per sorted piece a capsule (c0,c2 | reach,hmax), the winding
// accumulation rows (H x (W+1)) and the result (thickness per pixel).
layout(std430, binding=5) restrict buffer Bounds { vec4 bounds[]; };
layout(std430, binding=6) restrict buffer Winding { int winding[]; };
layout(std430, binding=7) restrict buffer Result { float result[]; };
// Output: per pixel, packHalf2x16(hi, lo) of thickness / valueScale.
layout(std430, binding=8) restrict buffer Packed { uint packed[]; };
// Pixel (i, j) centre: origin + (i + 0.5) * xStep + (j + 0.5) * yStep.
layout(push_constant) uniform Parameters {
  uint edgeCount, recordCapacity, pieceCapacity, maxSteps;
  float radiusLimit, valueScale, pixelWorld, pad0;
  vec2 origin, xStep, yStep;
  uvec2 size;
};
vec2 pixelCenter(uvec2 index) { return origin+(float(index.x)+.5)*xStep+(float(index.y)+.5)*yStep; }
// counters: 0 records, 1 pieces, 2 overflow bits, 3 max sweep steps,
// 4..7 indirect draw, then bucket histogram, bucket cursors, indirect dispatch.
const uint BUCKETS=1024u, HISTOGRAM=8u, CURSOR=HISTOGRAM+BUCKETS, DISPATCH=CURSOR+BUCKETS;
const float BUCKET_RATIO=1.01;
const float CULL_TIE=1e-6;

vec2 perp(vec2 d) { return vec2(-d.y, d.x); }
float cross2(vec2 a, vec2 b) { return a.x*b.y-a.y*b.x; }
float poly(vec3 q, float t) { return (q.z*t+q.y)*t+q.x; }
// Real roots of q.x + q.y t + q.z t^2 (numerically stable form).
uint roots(vec3 q, out vec2 r) {
  r=vec2(0);
  if (q.z==0) { if (q.y==0) return 0u; r.x=-q.x/q.y; return 1u; }
  float disc=q.y*q.y-4*q.z*q.x;
  if (disc<0) return 0u;
  float s=sqrt(disc), v=-.5*(q.y+(q.y>=0 ? s : -s));
  if (v==0) { r.x=-q.y/(2*q.z); return 1u; }
  r=vec2(v/q.z, q.x/v); return 2u;
}
bool reflex(uint i) {
  Edge e=edges[i];
  return cross2(e.a-edges[e.previous].a, e.b-e.a)<0;
}
// Record layout: A=(origin, axis), B=coefficients, C=(lo, hi, kind, site).
//   LINE: centre origin+t*axis (unit speed), radius B.x+B.y*t (|B.y|<=1).
//   FAN : disks through vertex origin, centre origin+h*d(tau) with d the
//         half-angle rotation of axis, radius h=B.x(1+tau^2)/(B.y+B.z tau+B.w tau^2).
// Both are well conditioned: radius never changes faster than the centre.
const uint KIND_LINE=0u, KIND_FAN=1u;
vec2 fanDirection(vec2 e1, float tau) {
  vec2 e2=vec2(e1.y, -e1.x);
  return ((1-tau*tau)*e1+2*tau*e2)/(1+tau*tau);
}
float recordRadius(vec4 A, vec4 B, vec4 C, float t) {
  if (uint(C.z)==KIND_LINE) return B.x+B.y*t;
  return B.x*(1+t*t)/poly(B.yzw, t);
}
vec2 recordCenter(vec4 A, vec4 B, vec4 C, float t) {
  if (uint(C.z)==KIND_LINE) return A.xy+t*A.zw;
  return A.xy+recordRadius(A, B, C, t)*fanDirection(A.zw, t);
}
// Largest radius among the record's disks on [lo,hi] that contain p, or -1.
float evaluateRecord(vec4 A, vec4 B, vec4 C, float lo, float hi, vec2 p) {
  float best=-1; vec3 g; float shift=0;
  if (uint(C.z)==KIND_LINE) {
    // |c(s)-p|^2 <= r(s)^2 in w=s-sp around p's projection sp.
    vec2 d=p-A.xy; float sp=dot(d, A.zw); vec2 off=d-sp*A.zw;
    float rp=B.x+B.y*sp;
    g=vec3(dot(off, off)-rp*rp, -2*rp*B.y, 1-B.y*B.y); shift=sp;
  } else {
    // Disks through q: |q-p|^2 Q(tau) + 2K((1-tau^2)E1 + 2tau E2) <= 0.
    vec2 d=A.xy-p, e2=vec2(A.w, -A.z);
    float D=dot(d, d), E1=dot(A.zw, d), E2=dot(e2, d), K=B.x;
    g=vec3(D*B.y+2*K*E1, D*B.z+4*K*E2, D*B.w-2*K*E1);
  }
  if (poly(g, lo-shift)<=0) best=max(best, recordRadius(A, B, C, lo));
  if (poly(g, hi-shift)<=0) best=max(best, recordRadius(A, B, C, hi));
  vec2 r; uint n=roots(g, r);
  for (uint i=0u; i<n; ++i) {
    // A root a few ulps outside [lo,hi] (t=shift+r loses bits) still marks
    // p on that end disk's boundary: clamp it rather than lose the disk.
    float t=shift+r[i], slack=4e-7*(abs(shift)+abs(r[i]))+1e-12;
    if (t>=lo-slack && t<=hi+slack) best=max(best, recordRadius(A, B, C, clamp(t, lo, hi)));
  }
  return best;
}
uint bucketOf(float hmax) {
  return uint(clamp(floor(log(radiusLimit*1.01/max(hmax, 1e-30))/log(BUCKET_RATIO)), 0., float(BUCKETS-1u)));
}
