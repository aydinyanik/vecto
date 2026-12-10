// Shared CPU/SkSL extraction from straight, encoded RGB. CHANNEL_REAL is double
// on the CPU and float on the GPU; the caller supplies min/max/floor.
VECTO_IMAGE_CHANNEL_MATH(
  if (channel==0) return r;
  if (channel==1) return g;
  if (channel==2) return b;
  if (channel==3) return a;
  if (channel==6) return r*0.2126+g*0.7152+b*0.0722;
  CHANNEL_REAL high=max(max(r,g),b), low=min(min(r,g),b), delta=high-low;
  if (channel==7) return high;
  if (channel==5) return high>1e-8 ? delta/high : 0.0;
  if (delta<1e-8) return 0.0;
  CHANNEL_REAL hue=high==r ? (g-b)/delta : high==g ? (b-r)/delta+2.0 : (r-g)/delta+4.0;
  hue/=6.0;
  return hue-floor(hue);
)
