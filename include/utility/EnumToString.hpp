#pragma once

#include <meta>
#include <string_view>
#include <type_traits>

template <typename T>
  requires std::is_enum_v<T>
constexpr std::string_view enum_to_string(T val) {
#ifndef __clangd__
  template for (constexpr auto e :
                std::define_static_array(std::meta::enumerators_of(^^T))) {
    if (val == [:e:]) {
      return std::meta::identifier_of(e);
    }
  }
#endif
  return "<unknown>";
}
