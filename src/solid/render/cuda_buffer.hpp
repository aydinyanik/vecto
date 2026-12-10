#pragma once
#include "cuda_driver.hpp"
#include "render_budget.hpp"
#include <cstddef>
#include <cstdint>
#include <source_location>
#include <string_view>
#include <utility>

namespace vecto::solid {
inline thread_local std::uint64_t buffer_allocations{};
inline void cuda_check(CUresult result, std::string_view operation={},
    const std::source_location location=std::source_location::current()) {
  if (result==CUDA_SUCCESS) return;
  const char* message{};cuda().cuGetErrorString(result,&message);
  // Appended in place: GCC 14 reports a false array-bounds overflow for the inlined chain of
  // rvalue string concatenations at some call sites.
  std::string text("CUDA: ");
  text.append(message ? message : "unknown error");
  if (!operation.empty()) text.append(" during ").append(operation);
  text.append(" at ").append(location.file_name()).append(":").append(std::to_string(location.line()));
  throw std::runtime_error(text);
}
// Adapter-owned storage, always destroyed while its CUDA context is current.
struct Buffer {
  CUdeviceptr data{};
  std::size_t size{};
  std::shared_ptr<RenderBudget::Reservation> reservation;
  void account(const std::shared_ptr<RenderBudget>& budget,RenderAllocation kind) {
    if (!reservation) reservation=budget->reserve(kind,size);
  }
  Buffer()=default;
  Buffer(const Buffer&)=delete;
  Buffer& operator=(const Buffer&)=delete;
  Buffer(Buffer&& other) noexcept : data(std::exchange(other.data,0)), size(std::exchange(other.size,0)),
      reservation(std::move(other.reservation)) {}
  Buffer& operator=(Buffer&& other) noexcept {
    if (this!=&other) {
      if (data) cuda().cuMemFree(data);
      data=std::exchange(other.data,0);size=std::exchange(other.size,0);
      reservation=std::move(other.reservation);
    }
    return *this;
  }
  ~Buffer() {if (data) cuda().cuMemFree(data);}
  void reset() {
    if (data) cuda_check(cuda().cuMemFree(data));
    data=0;size=0;
    if (reservation) reservation->resize(0);
  }
  void allocate(std::size_t bytes,const void* source=nullptr) {
    if (size!=bytes) {
      reset();
      if (reservation) reservation->resize(bytes);
      if (bytes) {cuda_check(cuda().cuMemAlloc(&data,bytes));size=bytes;++buffer_allocations;}
    }
    if (source) cuda_check(cuda().cuMemcpyHtoD(data,source,bytes));
  }
};
}
