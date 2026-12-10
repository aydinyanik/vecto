#pragma once

#include <type_traits>

namespace vecto::core {
// T with the constness of Owner, for lookups that return pointers into either a
// const or a mutable owner.
template <class Owner, class T> using match_const_t = std::conditional_t<std::is_const_v<Owner>, const T, T>;
}  // namespace vecto::core
