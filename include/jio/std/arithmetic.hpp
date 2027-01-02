#pragma once

// Integer arithmetic that does not overflow by accident, for what the standard library has not
// (yet) for every compiler.
//
//   saturating_add, saturating_sub, saturating_mul, saturating_div, saturating_cast
//       the result is the value clamped to the range of the type: C++26 <numeric>, with the names
//       of its final text (libstdc++ has them, libc++ has the earlier names add_sat and
//       saturate_cast, so the standard functions are not forwarded to)
//   checked_add, checked_sub, checked_mul
//       give the result as a std::expected, or std::errc::value_too_large if it is not
//       representable (what ckd_add of C23 does, as a value that can be chained with and_then)
//
// The types are the integer types, not bool and not the character types, and both operands have
// the same one.

#include <jio/std/contract.hpp>

#include <concepts>
#include <expected>
#include <limits>
#include <system_error>
#include <type_traits>
#include <utility>

namespace jio
{
    /// A signed or unsigned integer type: not bool, not a character type.
    template <typename T>
    concept integer_type =
        std::integral<T> && !std::same_as<std::remove_cv_t<T>, bool> &&
        !std::same_as<std::remove_cv_t<T>, char> && !std::same_as<std::remove_cv_t<T>, wchar_t> &&
        !std::same_as<std::remove_cv_t<T>, char8_t> &&
        !std::same_as<std::remove_cv_t<T>, char16_t> &&
        !std::same_as<std::remove_cv_t<T>, char32_t>;

    /// @return x + y, or errc::value_too_large if it is not representable
    template <integer_type T>
    [[nodiscard]] constexpr std::expected<T, std::errc> checked_add(T x, T y) noexcept
    {
        constexpr T low = std::numeric_limits<T>::min();
        constexpr T high = std::numeric_limits<T>::max();
        if constexpr (std::is_unsigned_v<T>)
        {
            if (y > high - x)
                return std::unexpected(std::errc::value_too_large);
        }
        else
        {
            if ((y > 0 && x > high - y) || (y < 0 && x < low - y))
                return std::unexpected(std::errc::value_too_large);
        }
        return static_cast<T>(x + y);
    }

    /// @return x - y, or errc::value_too_large if it is not representable
    template <integer_type T>
    [[nodiscard]] constexpr std::expected<T, std::errc> checked_sub(T x, T y) noexcept
    {
        constexpr T low = std::numeric_limits<T>::min();
        constexpr T high = std::numeric_limits<T>::max();
        if constexpr (std::is_unsigned_v<T>)
        {
            if (x < y)
                return std::unexpected(std::errc::value_too_large);
        }
        else
        {
            if ((y < 0 && x > high + y) || (y > 0 && x < low + y))
                return std::unexpected(std::errc::value_too_large);
        }
        return static_cast<T>(x - y);
    }

    /// @return x * y, or errc::value_too_large if it is not representable
    template <integer_type T>
    [[nodiscard]] constexpr std::expected<T, std::errc> checked_mul(T x, T y) noexcept
    {
        constexpr T low = std::numeric_limits<T>::min();
        constexpr T high = std::numeric_limits<T>::max();
        if (x == 0 || y == 0)
            return T{0};
        if constexpr (std::is_unsigned_v<T>)
        {
            if (y > high / x)
                return std::unexpected(std::errc::value_too_large);
        }
        else if (x > 0)
        {
            if (y > 0 ? x > high / y : y < low / x)
                return std::unexpected(std::errc::value_too_large);
        }
        else if (y > 0)
        {
            if (x < low / y)
                return std::unexpected(std::errc::value_too_large);
        }
        else if (x < high / y) // both negative: the product is positive
        {
            return std::unexpected(std::errc::value_too_large);
        }
        return static_cast<T>(x * y);
    }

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
