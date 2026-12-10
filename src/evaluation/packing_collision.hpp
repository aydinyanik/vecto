#pragma once
#include "vecto/core/evaluator.hpp"
namespace vecto::core::packing_detail {
struct RingSet { std::vector<std::vector<Point>> rings; FillRule rule; };
struct Source { Rect bounds; std::vector<const DrawItem*> items; std::shared_ptr<const std::vector<RingSet>> shapes; };
struct Span { int y, left, right; };
struct Sprite { std::vector<Span> spans; int left{}, top{}, right{}, bottom{}; };


// Packed occupancy avoids byte-by-byte scans across long glyph spans.
class OccupancyBoard final {
 public:
  explicit OccupancyBoard(std::size_t cells):words_((cells+63)/64){}
  bool overlaps(std::size_t start,std::size_t length) const {
    if(length==0)return false;
    const auto first=start/64,last=(start+length-1)/64;
    for(auto word=first;word<=last;++word)
      if(words_[word]&mask(word,first,last,start,length))return true;
    return false;
  }
  void occupy(std::size_t start,std::size_t length) {
    if(length==0)return;
    const auto first=start/64,last=(start+length-1)/64;
    for(auto word=first;word<=last;++word)words_[word]|=mask(word,first,last,start,length);
  }
 private:
  static std::uint64_t mask(std::size_t word,std::size_t first,std::size_t last,
                            std::size_t start,std::size_t length) {
    const auto left=word==first?start%64:0,right=word==last?(start+length-1)%64:63;
    return (~std::uint64_t{}<<left)&(~std::uint64_t{}>>(63-right));
  }
  std::vector<std::uint64_t> words_;
};
RingSet flatten(const DrawItem&, AffineTransform relative, double cell);
Sprite rasterize(const Source&, AffineTransform transform, double cell, double padding, bool envelope);
}
