# SMAA lookup tables

Unmodified `Textures/AreaTex.h`, `Textures/SearchTex.h` and `LICENSE.txt` from
[iryoku/smaa](https://github.com/iryoku/smaa), revision
`71c806a838bdd7d517df19192a20f0c61b3ca29d`.

`src/renderer/skia_smaa.cpp` adapts that revision's `SMAA.hlsl` spatial 1x
weight calculation to SkSL/pixel coordinates, retaining diagonal searches,
crossing-edge disambiguation, area tables and corner detection. Edge detection
adds coverage to the color metric; reconstruction uses Vecto's linear,
premultiplied working colors. No MSAA/jittered sampling or T2x is implied.

The upstream permissive license is in `LICENSE.txt` and the table headers.
No upstream runtime or external library is required.
