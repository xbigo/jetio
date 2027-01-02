#pragma once

// Integer operations whose result is the value clamped to the range of the type, as C++26
// <numeric> has them, with the names of its final text (libstdc++ has them, libc++ has the
// earlier names add_sat and saturate_cast, so the standard functions are not forwarded to):
// saturating_add, saturating_sub, saturating_mul, saturating_div and saturating_cast.
//
// The types are the integer types (see checked.hpp), and both operands have the same one.

#include <jio/std/checked.hpp>
#include <jio/std/contract.hpp>

#include <limits>
#include <type_traits>
#include <utility>

namespace jio
{
    /// @return x + y, or the nearest value of T if it is not representable
    template <integer_type T> [[nodiscard]] constexpr T saturating_add(T x, T y) noexcept
    {
        return checked_add(x, y).value_or((std::is_signed_v<T> && y < 0)
                                              ? std::numeric_limits<T>::min()
                                              : std::numeric_limits<T>::max());
    }

    /// @return x - y, or the nearest value of T if it is not representable
    template <integer_type T> [[nodiscard]] constexpr T saturating_sub(T x, T y) noexcept
    {
        return checked_sub(x, y).value_or((std::is_unsigned_v<T> || y > 0)
                                              ? std::numeric_limits<T>::min()
                                              : std::numeric_limits<T>::max());
    }

    /// @return x * y, or the nearest value of T if it is not representable
    template <integer_type T> [[nodiscard]] constexpr T saturating_mul(T x, T y) noexcept
    {
        return checked_mul(x, y).value_or((std::is_signed_v<T> && ((x < 0) != (y < 0)))
                                              ? std::numeric_limits<T>::min()
                                              : std::numeric_limits<T>::max());
    }

    /// Only the smallest value divided by -1 is not representable.
    /// @pre y != 0
    /// @return x / y, or the largest value of T if it is not representable
    template <integer_type T> [[nodiscard]] constexpr T saturating_div(T x, T y) noexcept
    {
        JIO_Expects(y != 0);
        if constexpr (std::is_signed_v<T>)
        {
            if (x == std::numeric_limits<T>::min() && y == T{-1})
                return std::numeric_limits<T>::max();
        }
        return static_cast<T>(x / y);
    }

    /// @return x, or the nearest value of R if it is not representable
    template <integer_type R, integer_type T>
    [[nodiscard]] constexpr R saturating_cast(T x) noexcept
    {
        if (std::cmp_less(x, std::numeric_limits<R>::min()))
            return std::numeric_limits<R>::min();
        if (std::cmp_greater(x, std::numeric_limits<R>::max()))
            return std::numeric_limits<R>::max();
        return static_cast<R>(x);
    }
} // namespace jio
