#pragma once
#include "render.hpp"

namespace vecto::solid {
// Worker-confined CPU-only OIDN adapter. Raw transport buffers remain immutable.
class CpuDenoiser {
public:
  explicit CpuDenoiser(unsigned threads, std::shared_ptr<RenderBudget> = {});
  ~CpuDenoiser();
  bool filter(const RenderResult& sums,unsigned samples,unsigned width,unsigned height,const DenoiseProgress&);
  const RenderResult& result() const;
  std::size_t allocated_bytes() const; // owned host buffers; OIDN scratch is measured in process RSS
  unsigned threads() const;
private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
