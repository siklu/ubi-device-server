// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#pragma once

#include <type_traits>
#include <utility>
#include <variant>

namespace ubi_device_server {

/**
 * @brief The value of an operation that has nothing to return but its success
 *
 */
struct Unit {};

/**
 * @brief The error of a failed operation. Created with MakeUnexpected()
 *
 */
template <class E>
struct Unexpected {
  E error;
};

template <class E>
Unexpected<std::decay_t<E>> MakeUnexpected(E&& error) {
  return {std::forward<E>(error)};
}

/**
 * @brief Either the value of an operation that passed, or the error of one that
 * failed.
 *
 * Its interface follows folly::Expected. The server does not link folly,
 * which is licensed Apache-2.0, a license that GPL-2.0-only code cannot be
 * combined with.
 *
 */
template <class T, class E>
class Result {
 public:
  // Not explicit, so that a function can return a value or MakeUnexpected()
  Result(const T& value) : state_(std::in_place_index<kValue>, value) {}
  Result(T&& value) : state_(std::in_place_index<kValue>, std::move(value)) {}
  Result(Unexpected<E> unexpected)
      : state_(std::in_place_index<kError>, std::move(unexpected)) {}

  [[nodiscard]] bool hasError() const { return state_.index() == kError; }
  explicit operator bool() const { return !hasError(); }

  // value() of a failed result and error() of a passed one throw
  // std::bad_variant_access
  [[nodiscard]] T& value() { return std::get<kValue>(state_); }
  [[nodiscard]] const T& value() const { return std::get<kValue>(state_); }
  [[nodiscard]] const E& error() const {
    return std::get<kError>(state_).error;
  }

 private:
  static constexpr std::size_t kValue = 0;
  static constexpr std::size_t kError = 1;

  std::variant<T, Unexpected<E>> state_;
};

}  // namespace ubi_device_server
