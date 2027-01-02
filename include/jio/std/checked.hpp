#pragma once

// Integer operations that tell when the result is not representable: checked_add, checked_sub
// and checked_mul give the result as a std::expected, or std::errc::value_too_large (what
// ckd_add of C23 does, as a value that can be chained with and_then).
//
// The types are the integer types, not bool and not the character types, and both operands have
// the same one.

#include <concepts>
#include <expected>
#include <limits>
#include <system_error>
#include <type_traits>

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
} // namespace jio
