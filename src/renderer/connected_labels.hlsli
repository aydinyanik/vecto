// Connected-component labelling shared by Remove Small Details and Flood Fill.
// Regions are labelled per 16x16 tile in groupshared memory, joined across tile
// borders with lock-free union-find (the smaller pixel index becomes the root) and
// flattened, so every pixel's label is the smallest pixel index of its region.
// The including shader declares `storage`, `width`, `labelOffset` and
// `bool connects(uint i, uint j, bool diagonal)` before this file.
//
// Neighbors visited once per undirected edge: left and up (4-connected), then
// up-left and up-right (8-connected). `neighbors` selects the first 2 or all 4.
static const int2 BACKWARD[4] = { int2(-1,0), int2(0,-1), int2(-1,-1), int2(1,-1) };
groupshared uint tileParent[256];
uint label(uint i) { return storage.Load(labelOffset + 4*i); }
uint findTile(uint a) {
  uint p = tileParent[a];
  while (p != a) { a = p; p = tileParent[a]; }
  return a;
}
void joinTile(uint a, uint b) {
  for (;;) {
    a = findTile(a); b = findTile(b);
    if (a == b) return;
    uint high = max(a,b), low = min(a,b), previous;
    InterlockedMin(tileParent[high], low, previous);
    if (previous == high) return;
    if (a == high) a = previous; else b = previous;
  }
}
uint findGlobal(uint a) {
  uint p = label(a);
  while (p != a) { a = p; p = label(a); }
  return a;
}
void joinGlobal(uint a, uint b) {
  for (;;) {
    a = findGlobal(a); b = findGlobal(b);
    if (a == b) return;
    uint high = max(a,b), low = min(a,b), previous;
    storage.InterlockedMin(labelOffset + 4*high, low, previous);
    if (previous == high) return;
    if (a == high) a = previous; else b = previous;
  }
}
// Tile pass: every thread of the group calls it (it synchronizes the group). Each
// pixel's label becomes the global index of its tile-local root.
void labelTile(uint3 group, uint3 local, uint lane, bool inside, uint neighbors) {
  uint x = group.x*16 + local.x, y = group.y*16 + local.y;
  uint i = y*width + x;
  tileParent[lane] = lane;
  GroupMemoryBarrierWithGroupSync();
  if (inside) for (uint k = 0; k < neighbors; ++k) {
    int lx = int(local.x) + BACKWARD[k].x, ly = int(local.y) + BACKWARD[k].y;
    if (lx < 0 || ly < 0 || lx > 15 || int(x) + BACKWARD[k].x >= int(width)) continue;
    uint j = uint(int(y) + BACKWARD[k].y)*width + uint(int(x) + BACKWARD[k].x);
    if (connects(i, j, BACKWARD[k].x != 0 && BACKWARD[k].y != 0)) joinTile(lane, uint(ly)*16 + uint(lx));
  }
  GroupMemoryBarrierWithGroupSync();
  uint root = findTile(lane);
  if (inside) storage.Store(labelOffset + 4*i, (group.y*16 + root/16)*width + group.x*16 + root%16);
}
// Border pass: joins a pixel with its backward neighbors in other tiles.
void joinTileBorders(uint x, uint y, uint neighbors) {
  uint i = y*width + x;
  for (uint k = 0; k < neighbors; ++k) {
    int nx = int(x) + BACKWARD[k].x, ny = int(y) + BACKWARD[k].y;
    if (nx < 0 || ny < 0 || nx >= int(width)) continue;
    if (uint(nx)/16 == x/16 && uint(ny)/16 == y/16) continue;
    uint j = uint(ny)*width + uint(nx);
    if (connects(i, j, BACKWARD[k].x != 0 && BACKWARD[k].y != 0)) joinGlobal(i, j);
  }
}
// Flatten pass: every label points straight at its root.
void flattenLabel(uint i) { storage.Store(labelOffset + 4*i, findGlobal(i)); }
