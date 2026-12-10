#pragma once
namespace vecto::renderer::detail {
#define CHANNEL_REAL float
#define VECTO_CHANNEL_STRING(...) #__VA_ARGS__
#define VECTO_IMAGE_CHANNEL_MATH(...) VECTO_CHANNEL_STRING(__VA_ARGS__)
inline constexpr char kImageChannelMath[]="float imageChannel(float r,float g,float b,float a,int channel) {"
#include "vecto/core/image_channel_math.inc"
"}";
#undef VECTO_IMAGE_CHANNEL_MATH
#undef VECTO_CHANNEL_STRING
#undef CHANNEL_REAL
} // namespace vecto::renderer::detail
