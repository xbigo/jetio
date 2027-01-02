#pragma once

// Bit operations for the enumerations that are sets of flags: `a | b`, `a & b`, `a ^ b`, `~a`,
// their assignments, and has_flag. An enumeration opts in by a specialization of the variable
// template, next to its definition (as std::ranges::enable_view does):
//
//   enum class open_flags : unsigned { none = 0, a = 1, b = 2 };
//   template <> inline constexpr bool jio::enable_bitmask<open_flags> = true;
//
// The underlying type must be fixed, which is the case of every enum class, so that a value
// with bits that no enumerator has is a value of the enumeration.

#include <concepts>
#include <type_traits>

namespace jio
{
    /// True for the enumerations that are sets of flags, by specialization.
    template <typename E> inline constexpr bool enable_bitmask = false;

    template <typename E>
    concept bitmask_enum = std::is_enum_v<E> && enable_bitmask<E>;

    template <bitmask_enum E> constexpr E operator|(E lhs, E rhs) noexcept
    {
        using U = std::underlying_type_t<E>;
        return static_cast<E>(static_cast<U>(lhs) | static_cast<U>(rhs));
    }
    template <bitmask_enum E> constexpr E operator&(E lhs, E rhs) noexcept
    {
        using U = std::underlying_type_t<E>;
        return static_cast<E>(static_cast<U>(lhs) & static_cast<U>(rhs));
    }
    template <bitmask_enum E> constexpr E operator^(E lhs, E rhs) noexcept
    {
        using U = std::underlying_type_t<E>;
        return static_cast<E>(static_cast<U>(lhs) ^ static_cast<U>(rhs));
    }
    template <bitmask_enum E> constexpr E operator~(E value) noexcept
    {
        using U = std::underlying_type_t<E>;
        return static_cast<E>(~static_cast<U>(value));
    }
    template <bitmask_enum E> constexpr E &operator|=(E &lhs, E rhs) noexcept
    {
        return lhs = lhs | rhs;
    }
    template <bitmask_enum E> constexpr E &operator&=(E &lhs, E rhs) noexcept
    {
        return lhs = lhs & rhs;
    }
    template <bitmask_enum E> constexpr E &operator^=(E &lhs, E rhs) noexcept
    {
        return lhs = lhs ^ rhs;
    }

    /// @return true if any of the bits of `flag` is set in `set`; for a flag of one bit, if it
    ///         is set
    template <bitmask_enum E> constexpr bool has_flag(E set, E flag) noexcept
    {
        return (set & flag) != static_cast<E>(0);
    }
} // namespace jio
